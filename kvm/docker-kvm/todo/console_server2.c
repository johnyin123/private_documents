#define _GNU_SOURCE
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BUF_SIZE 4096
#define CTL_BUF_SIZE 2048
#define CTL_SOCK_PATH "/tmp/console_ctl.sock"
typedef struct ConnNode {
    char *uri;
    virConnectPtr conn;
    int ref_count;
    struct ConnNode *next;
} ConnNode;
struct ActiveSession;
typedef struct ListenerEndpoint {
    ConnNode *conn_node;
    char *uuid;
    char *dev_name;
    char *sock_path;
    int listen_fd;
    int listen_watch;
    struct ActiveSession *active;
    struct ListenerEndpoint *next;
} ListenerEndpoint;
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
typedef struct {
    int fd;
    int watch;
    char buf[CTL_BUF_SIZE];
    size_t len;
} CtlClient;
static ConnNode *g_conns = NULL;
static ListenerEndpoint *g_listeners = NULL;
static int g_ctl_fd = -1;
static int g_ctl_watch = -1;
static volatile sig_atomic_t g_running = 1;
static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}
/* --- JSON Helpers --- */
static void json_escape(const char *src, char *dst, size_t dst_size) {
    if (dst_size == 0) return;
    size_t j = 0;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    for (size_t i = 0; src[i] != '\0' && j + 7 < dst_size; i++) {
        unsigned char c = (unsigned char)src[i];
        switch (c) {
            case '"':  dst[j++] = '\\'; dst[j++] = '"';  break;
            case '\\': dst[j++] = '\\'; dst[j++] = '\\'; break;
            case '\b': dst[j++] = '\\'; dst[j++] = 'b';  break;
            case '\f': dst[j++] = '\\'; dst[j++] = 'f';  break;
            case '\n': dst[j++] = '\\'; dst[j++] = 'n';  break;
            case '\r': dst[j++] = '\\'; dst[j++] = 'r';  break;
            case '\t': dst[j++] = '\\'; dst[j++] = 't';  break;
            default:
                if (c < 0x20) {
                    j += (size_t)snprintf(dst + j, dst_size - j, "\\u%04x", c);
                } else {
                    dst[j++] = (char)c;
                }
                break;
        }
    }
    dst[j] = '\0';
}
static void write_all(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w > 0) {
            off += (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}
static void send_json_status(int fd, bool ok, const char *message) {
    char esc_msg[1024];
    char out[1280];
    json_escape(message, esc_msg, sizeof(esc_msg));
    int n = snprintf(out, sizeof(out), "{\"ok\":%s,\"message\":\"%s\"}\n",
                     ok ? "true" : "false", esc_msg);
    if (n > 0) write_all(fd, out, (size_t)n);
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
    if (!conn) return NULL;
    ConnNode *node = calloc(1, sizeof(ConnNode));
    if (!node) {
        virConnectClose(conn);
        return NULL;
    }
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
    if (s->to_sock_len == 0) stream_events |= VIR_STREAM_EVENT_READABLE;
    if (s->to_stream_len > s->to_stream_off) stream_events |= VIR_STREAM_EVENT_WRITABLE;
    virStreamEventUpdateCallback(s->st, stream_events);
    int fd_events = 0;
    if (s->to_stream_len == 0) fd_events |= VIR_EVENT_HANDLE_READABLE;
    if (s->to_sock_len > s->to_sock_off) fd_events |= VIR_EVENT_HANDLE_WRITABLE;
    virEventUpdateHandle(s->client_watch, fd_events);
}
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
/* --- Stream & Client Socket Event Callbacks --- */
static void on_stream_event(virStreamPtr st, int events, void *opaque) {
    ActiveSession *s = (ActiveSession *)opaque;
    if (events & (VIR_STREAM_EVENT_ERROR | VIR_STREAM_EVENT_HANGUP)) {
        close_session(s);
        return;
    }
    if ((events & VIR_STREAM_EVENT_WRITABLE) && s->to_stream_len > s->to_stream_off) {
        int sent = virStreamSend(st, s->to_stream_buf + s->to_stream_off,
                                 s->to_stream_len - s->to_stream_off);
        if (sent > 0) {
            s->to_stream_off += (size_t)sent;
            if (s->to_stream_off == s->to_stream_len) s->to_stream_off = s->to_stream_len = 0;
        } else if (sent != -2) {
            close_session(s);
            return;
        }
    }
    if ((events & VIR_STREAM_EVENT_READABLE) && s->to_sock_len == 0) {
        int got = virStreamRecv(st, s->to_sock_buf, sizeof(s->to_sock_buf));
        if (got > 0) {
            s->to_sock_len = (size_t)got;
            s->to_sock_off = 0;
            ssize_t w = write(s->client_fd, s->to_sock_buf, s->to_sock_len);
            if (w > 0) {
                s->to_sock_off += (size_t)w;
                if (s->to_sock_off == s->to_sock_len) s->to_sock_off = s->to_sock_len = 0;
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
static void on_client_event(int watch, int fd, int events, void *opaque) {
    (void)watch;
    ActiveSession *s = (ActiveSession *)opaque;
    if (events & (VIR_EVENT_HANDLE_ERROR | VIR_EVENT_HANDLE_HANGUP)) {
        close_session(s);
        return;
    }
    if ((events & VIR_EVENT_HANDLE_WRITABLE) && s->to_sock_len > s->to_sock_off) {
        ssize_t sent = write(fd, s->to_sock_buf + s->to_sock_off,
                             s->to_sock_len - s->to_sock_off);
        if (sent > 0) {
            s->to_sock_off += (size_t)sent;
            if (s->to_sock_off == s->to_sock_len) s->to_sock_off = s->to_sock_len = 0;
        } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close_session(s);
            return;
        }
    }
    if ((events & VIR_EVENT_HANDLE_READABLE) && s->to_stream_len == 0) {
        ssize_t got = read(fd, s->to_stream_buf, sizeof(s->to_stream_buf));
        if (got > 0) {
            s->to_stream_len = (size_t)got;
            s->to_stream_off = 0;
            int sent = virStreamSend(s->st, s->to_stream_buf, s->to_stream_len);
            if (sent > 0) {
                s->to_stream_off += (size_t)sent;
                if (s->to_stream_off == s->to_stream_len) s->to_stream_off = s->to_stream_len = 0;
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
/* --- Accept Console Client --- */
static void on_listen_accept(int watch, int listen_fd, int events, void *opaque) {
    (void)watch;
    ListenerEndpoint *ep = (ListenerEndpoint *)opaque;
    if (!(events & VIR_EVENT_HANDLE_READABLE)) return;
    int client_fd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (client_fd < 0) return;
    if (ep->active) close_session(ep->active);
    virDomainPtr dom = virDomainLookupByUUIDString(ep->conn_node->conn, ep->uuid);
    if (!dom) {
        close(client_fd);
        return;
    }
    virStreamPtr st = virStreamNew(ep->conn_node->conn, VIR_STREAM_NONBLOCK);
    if (!st) {
        virDomainFree(dom);
        close(client_fd);
        return;
    }
    if (virDomainOpenConsole(dom, ep->dev_name, st, VIR_DOMAIN_CONSOLE_FORCE) < 0) {
        virStreamFree(st);
        virDomainFree(dom);
        close(client_fd);
        return;
    }
    virDomainFree(dom);
    ActiveSession *s = calloc(1, sizeof(ActiveSession));
    if (!s) {
        virStreamAbort(st);
        virStreamFree(st);
        close(client_fd);
        return;
    }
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
/* --- Add / Remove Mapping API --- */
static int add_console_listener(const char *uri, const char *uuid, const char *sock_path, const char *dev_name, char *errbuf, size_t errlen) {
    /* 1. Reject if already registered in memory */
    for (ListenerEndpoint *e = g_listeners; e; e = e->next) {
        if (strcmp(e->sock_path, sock_path) == 0) {
            snprintf(errbuf, errlen, "unix_sock already registered: %s", sock_path);
            return -1;
        }
    }
    /* 2. Reject if unix_sock already exists on disk */
    if (access(sock_path, F_OK) == 0) {
        snprintf(errbuf, errlen, "unix_sock already exists on disk: %s", sock_path);
        return -1;
    }
    /* 3. Validate sockaddr_un path length */
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        snprintf(errbuf, errlen, "unix_sock path too long (max %zu)", sizeof(addr.sun_path) - 1);
        return -1;
    }
    ConnNode *cnode = get_or_open_conn(uri);
    if (!cnode) {
        snprintf(errbuf, errlen, "virConnectOpen failed: %s", virGetLastErrorMessage());
        return -1;
    }
    /* 4. Validate domain UUID exists on this URI */
    virDomainPtr dom = virDomainLookupByUUIDString(cnode->conn, uuid);
    if (!dom) {
        snprintf(errbuf, errlen, "domain lookup failed: %s", virGetLastErrorMessage());
        release_conn(cnode);
        return -1;
    }
    virDomainFree(dom);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        snprintf(errbuf, errlen, "socket: %s", strerror(errno));
        release_conn(cnode);
        return -1;
    }
    /* Do not unlink(sock_path) before bind: kernel atomically enforces non-existence */
    strncpy(addr.sun_path, sock_path, sizeof(addr.sun_path) - 1);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        snprintf(errbuf, errlen, "bind (%s): %s", sock_path, strerror(errno));
        close(fd);
        release_conn(cnode);
        return -1;
    }
    if (listen(fd, 4) < 0) {
        snprintf(errbuf, errlen, "listen: %s", strerror(errno));
        unlink(sock_path);
        close(fd);
        release_conn(cnode);
        return -1;
    }
    ListenerEndpoint *ep = calloc(1, sizeof(ListenerEndpoint));
    if (!ep) {
        snprintf(errbuf, errlen, "out of memory");
        unlink(sock_path);
        close(fd);
        release_conn(cnode);
        return -1;
    }
    ep->conn_node = cnode;
    ep->uuid = strdup(uuid);
    ep->dev_name = (dev_name && *dev_name) ? strdup(dev_name) : NULL;
    ep->sock_path = strdup(sock_path);
    ep->listen_fd = fd;
    ep->listen_watch = virEventAddHandle(fd, VIR_EVENT_HANDLE_READABLE, on_listen_accept, ep, NULL);
    if (ep->listen_watch < 0) {
        snprintf(errbuf, errlen, "virEventAddHandle failed");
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
static int remove_console_listener(const char *key) {
    int removed = 0;
    ListenerEndpoint **pp = &g_listeners;
    while (*pp) {
        ListenerEndpoint *ep = *pp;
        if (strcmp(ep->sock_path, key) == 0 || strcmp(ep->uuid, key) == 0) {
            *pp = ep->next;
            if (ep->active) close_session(ep->active);
            if (ep->listen_watch >= 0) virEventRemoveHandle(ep->listen_watch);
            if (ep->listen_fd >= 0) close(ep->listen_fd);
            unlink(ep->sock_path);
            release_conn(ep->conn_node);
            free(ep->uuid);
            free(ep->dev_name);
            free(ep->sock_path);
            free(ep);
            removed++;
        } else {
            pp = &(*pp)->next;
        }
    }
    return removed;
}
/* --- Control Socket Handling (JSON Responses) --- */
static void send_json_list(int fd) {
    const char *hdr = "{\"ok\":true,\"mappings\":[";
    write_all(fd, hdr, strlen(hdr));
    bool first = true;
    char esc_uri[512], esc_uuid[128], esc_sock[512], esc_dev[128], item[1600];
    for (ListenerEndpoint *e = g_listeners; e; e = e->next) {
        json_escape(e->conn_node->uri, esc_uri, sizeof(esc_uri));
        json_escape(e->uuid, esc_uuid, sizeof(esc_uuid));
        json_escape(e->sock_path, esc_sock, sizeof(esc_sock));
        int n;
        if (e->dev_name) {
            json_escape(e->dev_name, esc_dev, sizeof(esc_dev));
            n = snprintf(item, sizeof(item),
                    "%s{\"libvirt_uri\":\"%s\",\"uuid\":\"%s\",\"unix_sock\":\"%s\",\"dev_name\":\"%s\",\"connected\":%s}",
                    first ? "" : ",", esc_uri, esc_uuid, esc_sock, esc_dev,
                    e->active ? "true" : "false");
        } else {
            n = snprintf(item, sizeof(item),
                    "%s{\"libvirt_uri\":\"%s\",\"uuid\":\"%s\",\"unix_sock\":\"%s\",\"dev_name\":null,\"connected\":%s}",
                    first ? "" : ",", esc_uri, esc_uuid, esc_sock, e->active ? "true" : "false");
        }
        if (n > 0) write_all(fd, item, (size_t)n);
        first = false;
    }
    const char *ftr = "]}\n";
    write_all(fd, ftr, strlen(ftr));
}
static void handle_ctl_command(int fd, char *line) {
    line[strcspn(line, "\r\n")] = '\0';
    if (!*line) return;
    char msg[512];
    char *saveptr = NULL;
    char *cmd = strtok_r(line, " \t", &saveptr);
    if (!cmd) return;
    if (strcasecmp(cmd, "ADD") == 0) {
        char *uri  = strtok_r(NULL, " \t", &saveptr);
        char *uuid = strtok_r(NULL, " \t", &saveptr);
        char *sock = strtok_r(NULL, " \t", &saveptr);
        char *dev  = strtok_r(NULL, " \t", &saveptr);
        if (!uri || !uuid || !sock) {
            send_json_status(fd, false, "usage: ADD <libvirt_uri>  <unix_sock> [dev_name]");
            return;
        }
        if (add_console_listener(uri, uuid, sock, dev, msg, sizeof(msg)) == 0) {
            char esc_uri[512], esc_uuid[128], esc_sock[512], out[1400];
            json_escape(uri, esc_uri, sizeof(esc_uri));
            json_escape(uuid, esc_uuid, sizeof(esc_uuid));
            json_escape(sock, esc_sock, sizeof(esc_sock));
            int n = snprintf(out, sizeof(out),
                    "{\"ok\":true,\"action\":\"add\",\"libvirt_uri\":\"%s\",\"uuid\":\"%s\",\"unix_sock\":\"%s\"}\n", esc_uri, esc_uuid, esc_sock);
            if (n > 0) write_all(fd, out, (size_t)n);
        } else {
            send_json_status(fd, false, msg);
        }
    } else if (strcasecmp(cmd, "DEL") == 0) {
        char *key = strtok_r(NULL, " \t", &saveptr);
        if (!key) {
            send_json_status(fd, false, "usage: DEL <unix_sock|uuid>");
            return;
        }
        int n = remove_console_listener(key);
        if (n > 0) {
            char out[128];
            int len = snprintf(out, sizeof(out),
                    "{\"ok\":true,\"action\":\"del\",\"removed\":%d}\n", n);
            if (len > 0) write_all(fd, out, (size_t)len);
        } else {
            snprintf(msg, sizeof(msg), "mapping not found: %s", key);
            send_json_status(fd, false, msg);
        }
    } else if (strcasecmp(cmd, "LIST") == 0) {
        send_json_list(fd);
    } else {
        send_json_status(fd, false, "unknown command (use ADD, DEL, LIST)");
    }
}
static void on_ctl_client_event(int watch, int fd, int events, void *opaque) {
    (void)watch;
    CtlClient *c = (CtlClient *)opaque;
    if (events & VIR_EVENT_HANDLE_READABLE) {
        ssize_t n = read(fd, c->buf + c->len, sizeof(c->buf) - 1 - c->len);
        if (n > 0) {
            c->len += (size_t)n;
            c->buf[c->len] = '\0';
            char *nl;
            while ((nl = strchr(c->buf, '\n')) != NULL) {
                *nl = '\0';
                handle_ctl_command(fd, c->buf);
                size_t consumed = (size_t)(nl - c->buf) + 1;
                memmove(c->buf, nl + 1, c->len - consumed + 1);
                c->len -= consumed;
            }
            if (c->len < sizeof(c->buf) - 1) return;
        }
    }
    virEventRemoveHandle(c->watch);
    close(c->fd);
    free(c);
}
static void on_ctl_accept(int watch, int listen_fd, int events, void *opaque) {
    (void)watch;
    (void)opaque;
    if (!(events & VIR_EVENT_HANDLE_READABLE)) return;
    int fd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    CtlClient *c = calloc(1, sizeof(CtlClient));
    if (!c) {
        close(fd);
        return;
    }
    c->fd = fd;
    c->watch = virEventAddHandle(fd, VIR_EVENT_HANDLE_READABLE, on_ctl_client_event, c, NULL);
    if (c->watch < 0) {
        close(fd);
        free(c);
    }
}
static int init_ctl_socket(const char *path) {
    g_ctl_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (g_ctl_fd < 0) return -1;
    unlink(path);
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (bind(g_ctl_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(g_ctl_fd, 8) < 0) {
        close(g_ctl_fd);
        return -1;
    }
    g_ctl_watch = virEventAddHandle(g_ctl_fd, VIR_EVENT_HANDLE_READABLE, on_ctl_accept, NULL, NULL);
    return g_ctl_watch < 0 ? -1 : 0;
}
static void cleanup_all(void) {
    while (g_listeners) {
        remove_console_listener(g_listeners->sock_path);
    }
    if (g_ctl_watch >= 0) virEventRemoveHandle(g_ctl_watch);
    if (g_ctl_fd >= 0) close(g_ctl_fd);
    unlink(CTL_SOCK_PATH);
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint);
    if (virEventRegisterDefaultImpl() < 0) return 1;
    if (init_ctl_socket(CTL_SOCK_PATH) < 0) {
        perror("init_ctl_socket");
        return 1;
    }
    while (g_running) {
        if (virEventRunDefaultImpl() < 0) break;
    }
    cleanup_all();
    return 0;
}
/* echo "ADD qemu:///system 550e8400-e29b-41d4-a716-446655440000 /tmp/vm1.sock" | socat - UNIX-CONNECT:/tmp/console_ctl.sock */
