#define _GNU_SOURCE
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BUF_SIZE 4096
typedef struct {
    const char *libvirt_uri;
    const char *uuid;
    const char *dev_name;   /* NULL for default console, or e.g. "serial0" */
    const char *unix_sock;
} ConsoleMapping;
/* Deduplicated libvirt connection pool node */
typedef struct ConnNode {
    char *uri;
    virConnectPtr conn;
    int ref_count;
    struct ConnNode *next;
} ConnNode;
struct ActiveSession;
/* Persistent listener endpoint for one (uri, uuid, unix_sock) */
typedef struct ListenerEndpoint {
    ConnNode *conn_node;
    char *uuid;
    char *dev_name;
    char *sock_path;
    int listen_fd;
    int listen_watch;
    struct ActiveSession *active; /* Currently connected client, if any */
    struct ListenerEndpoint *next;
} ListenerEndpoint;
/* Per-client active console session */
typedef struct ActiveSession {
    ListenerEndpoint *ep;
    virStreamPtr st;
    int client_fd;
    int client_watch;
    int stream_cb_active;
    int closing;
    char to_sock_buf[BUF_SIZE];
    size_t to_sock_len;
    size_t to_sock_off;
    char to_stream_buf[BUF_SIZE];
    size_t to_stream_len;
    size_t to_stream_off;
} ActiveSession;
static ConnNode *g_conns = NULL;
static ListenerEndpoint *g_listeners = NULL;
static volatile sig_atomic_t g_running = 1;
static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}
/* --- Connection Pool Helpers --- */
static ConnNode *get_or_open_conn(const char *uri) {
    for (ConnNode *n = g_conns; n; n = n->next) {
        if (strcmp(n->uri, uri) == 0) {
            n->ref_count++;
            return n;
        }
    }
    virConnectPtr conn = virConnectOpen(uri);
    if (!conn) {
        fprintf(stderr, "Failed to open URI %s: %s\n", uri, virGetLastErrorMessage());
        return NULL;
    }
    ConnNode *node = calloc(1, sizeof(ConnNode));
    node->uri = strdup(uri);
    node->conn = conn;
    node->ref_count = 1;
    node->next = g_conns;
    g_conns = node;
    return node;
}
static void release_conn(ConnNode *node) {
    if (!node) return;
    if (--node->ref_count <= 0) {
        ConnNode **pp = &g_conns;
        while (*pp && *pp != node) pp = &(*pp)->next;
        if (*pp) *pp = node->next;
        virConnectClose(node->conn);
        free(node->uri);
        free(node);
    }
}
/* --- Flow Control --- */
static void update_watches(ActiveSession *s) {
    if (s->closing) return;
    int stream_events = 0;
    if (s->to_sock_len == 0) {
        stream_events |= VIR_STREAM_EVENT_READABLE;
    }
    if (s->to_stream_len > s->to_stream_off) {
        stream_events |= VIR_STREAM_EVENT_WRITABLE;
    }
    virStreamEventUpdateCallback(s->st, stream_events);
    int fd_events = 0;
    if (s->to_stream_len == 0) {
        fd_events |= VIR_EVENT_HANDLE_READABLE;
    }
    if (s->to_sock_len > s->to_sock_off) {
        fd_events |= VIR_EVENT_HANDLE_WRITABLE;
    }
    virEventUpdateHandle(s->client_watch, fd_events);
}
/* --- Tear down active client session (keeps listener alive) --- */
static void close_session(ActiveSession *s) {
    if (!s || s->closing) return;
    s->closing = 1;
    if (s->client_watch >= 0) {
        virEventRemoveHandle(s->client_watch);
        s->client_watch = -1;
    }
    if (s->client_fd >= 0) {
        close(s->client_fd);
        s->client_fd = -1;
    }
    if (s->stream_cb_active && s->st) {
        virStreamEventRemoveCallback(s->st);
        s->stream_cb_active = 0;
    }
    if (s->st) {
        virStreamAbort(s->st);
        virStreamFree(s->st);
        s->st = NULL;
    }
    if (s->ep && s->ep->active == s) {
        s->ep->active = NULL;
    }
    free(s);
}
/* --- Libvirt Stream -> Client Unix Socket --- */
static void on_stream_event(virStreamPtr st, int events, void *opaque) {
    ActiveSession *s = (ActiveSession *)opaque;
    if (events & (VIR_STREAM_EVENT_ERROR | VIR_STREAM_EVENT_HANGUP)) {
        close_session(s);
        return;
    }
    if ((events & VIR_STREAM_EVENT_WRITABLE) && s->to_stream_len > s->to_stream_off) {
        int sent = virStreamSend(st, s->to_stream_buf + s->to_stream_off, s->to_stream_len - s->to_stream_off);
        if (sent > 0) {
            s->to_stream_off += sent;
            if (s->to_stream_off == s->to_stream_len) {
                s->to_stream_off = s->to_stream_len = 0;
            }
        } else if (sent != -2) {
            close_session(s);
            return;
        }
    }
    if ((events & VIR_STREAM_EVENT_READABLE) && s->to_sock_len == 0) {
        int got = virStreamRecv(st, s->to_sock_buf, sizeof(s->to_sock_buf));
        if (got > 0) {
            s->to_sock_len = got;
            s->to_sock_off = 0;
            ssize_t w = write(s->client_fd, s->to_sock_buf, s->to_sock_len);
            if (w > 0) {
                s->to_sock_off += w;
                if (s->to_sock_off == s->to_sock_len) {
                    s->to_sock_off = s->to_sock_len = 0;
                }
            } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                close_session(s);
                return;
            }
        } else if (got != -2) {
            close_session(s);
            return;
        }
    }
    update_watches(s);
}
/* --- Client Unix Socket -> Libvirt Stream --- */
static void on_client_event(int watch, int fd, int events, void *opaque) {
    (void)watch;
    ActiveSession *s = (ActiveSession *)opaque;
    if (events & (VIR_EVENT_HANDLE_ERROR | VIR_EVENT_HANDLE_HANGUP)) {
        close_session(s);
        return;
    }
    if ((events & VIR_EVENT_HANDLE_WRITABLE) && s->to_sock_len > s->to_sock_off) {
        ssize_t sent = write(fd, s->to_sock_buf + s->to_sock_off, s->to_sock_len - s->to_sock_off);
        if (sent > 0) {
            s->to_sock_off += sent;
            if (s->to_sock_off == s->to_sock_len) {
                s->to_sock_off = s->to_sock_len = 0;
            }
        } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close_session(s);
            return;
        }
    }
    if ((events & VIR_EVENT_HANDLE_READABLE) && s->to_stream_len == 0) {
        ssize_t got = read(fd, s->to_stream_buf, sizeof(s->to_stream_buf));
        if (got > 0) {
            s->to_stream_len = got;
            s->to_stream_off = 0;
            int sent = virStreamSend(s->st, s->to_stream_buf, s->to_stream_len);
            if (sent > 0) {
                s->to_stream_off += sent;
                if (s->to_stream_off == s->to_stream_len) {
                    s->to_stream_off = s->to_stream_len = 0;
                }
            } else if (sent != -2) {
                close_session(s);
                return;
            }
        } else if (got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            close_session(s);
            return;
        }
    }
    update_watches(s);
}
/* --- Accept Incoming Unix Client & Open Console Stream --- */
static void on_listen_accept(int watch, int listen_fd, int events, void *opaque) {
    (void)watch;
    ListenerEndpoint *ep = (ListenerEndpoint *)opaque;
    if (!(events & VIR_EVENT_HANDLE_READABLE)) return;
    int client_fd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (client_fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) perror("accept4");
        return;
    }
    /* Replace any previous active client session (single console owner) */
    if (ep->active) {
        close_session(ep->active);
    }
    virDomainPtr dom = virDomainLookupByUUIDString(ep->conn_node->conn, ep->uuid);
    if (!dom) {
        fprintf(stderr, "UUID %s lookup failed: %s\n", ep->uuid, virGetLastErrorMessage());
        close(client_fd);
        return;
    }
    virStreamPtr st = virStreamNew(ep->conn_node->conn, VIR_STREAM_NONBLOCK);
    if (!st) {
        virDomainFree(dom);
        close(client_fd);
        return;
    }
    /* VIR_DOMAIN_CONSOLE_FORCE ensures new client takes over stale console sessions */
    if (virDomainOpenConsole(dom, ep->dev_name, st, VIR_DOMAIN_CONSOLE_FORCE) < 0) {
        fprintf(stderr, "virDomainOpenConsole failed for %s: %s\n", ep->uuid, virGetLastErrorMessage());
        virStreamFree(st);
        virDomainFree(dom);
        close(client_fd);
        return;
    }
    virDomainFree(dom);
    ActiveSession *s = calloc(1, sizeof(ActiveSession));
    s->ep = ep;
    s->st = st;
    s->client_fd = client_fd;
    s->client_watch = -1;
    if (virStreamEventAddCallback(st, VIR_STREAM_EVENT_READABLE, on_stream_event, s, NULL) < 0) {
        close_session(s);
        return;
    }
    s->stream_cb_active = 1;
    s->client_watch = virEventAddHandle(client_fd, VIR_EVENT_HANDLE_READABLE, on_client_event, s, NULL);
    if (s->client_watch < 0) {
        close_session(s);
        return;
    }
    ep->active = s;
}
/* --- Create Listening Unix Socket Endpoint --- */
int add_console_listener(const ConsoleMapping *m) {
    ConnNode *cnode = get_or_open_conn(m->libvirt_uri);
    if (!cnode) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        perror("socket");
        release_conn(cnode);
        return -1;
    }
    unlink(m->unix_sock); /* Remove stale socket file if present */
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, m->unix_sock, sizeof(addr.sun_path) - 1);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        release_conn(cnode);
        return -1;
    }
    if (listen(fd, 4) < 0) {
        perror("listen");
        unlink(m->unix_sock);
        close(fd);
        release_conn(cnode);
        return -1;
    }
    ListenerEndpoint *ep = calloc(1, sizeof(ListenerEndpoint));
    ep->conn_node = cnode;
    ep->uuid = strdup(m->uuid);
    ep->dev_name = m->dev_name ? strdup(m->dev_name) : NULL;
    ep->sock_path = strdup(m->unix_sock);
    ep->listen_fd = fd;
    ep->listen_watch = virEventAddHandle(fd, VIR_EVENT_HANDLE_READABLE, on_listen_accept, ep, NULL);
    if (ep->listen_watch < 0) {
        unlink(ep->sock_path);
        close(fd);
        free(ep->uuid);
        free(ep->dev_name);
        free(ep->sock_path);
        free(ep);
        release_conn(cnode);
        return -1;
    }
    ep->next = g_listeners;
    g_listeners = ep;
    return 0;
}
static void cleanup_all(void) {
    while (g_listeners) {
        ListenerEndpoint *ep = g_listeners;
        g_listeners = ep->next;
        if (ep->active) close_session(ep->active);
        if (ep->listen_watch >= 0) virEventRemoveHandle(ep->listen_watch);
        if (ep->listen_fd >= 0) close(ep->listen_fd);
        unlink(ep->sock_path);
        release_conn(ep->conn_node);
        free(ep->uuid);
        free(ep->dev_name);
        free(ep->sock_path);
        free(ep);
    }
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint);
    if (virEventRegisterDefaultImpl() < 0) {
        fprintf(stderr, "Failed to register libvirt event loop\n");
        return 1;
    }
    ConsoleMapping inputs[] = {
        { "qemu:///system",          "550e8400-e29b-41d4-a716-446655440000", NULL, "/tmp/vm1.sock" },
        { "qemu:///system",          "550e8400-e29b-41d4-a716-446655440001", NULL, "/tmp/vm2.sock" },
        { "qemu+ssh://host2/system", "6ba7b810-9dad-11d1-80b4-00c04fd430c8", NULL, "/tmp/vm3.sock" },
    };
    size_t count = sizeof(inputs) / sizeof(inputs);
    for (size_t i = 0; i < count; i++) {
        add_console_listener(&inputs[i]);
    }
    while (g_running && g_listeners) {
        if (virEventRunDefaultImpl() < 0) {
            fprintf(stderr, "Event loop error: %s\n", virGetLastErrorMessage());
            break;
        }
    }
    cleanup_all();
    return 0;
}
