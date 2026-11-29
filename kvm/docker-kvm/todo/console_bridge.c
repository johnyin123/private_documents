#define _GNU_SOURCE
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUF_SIZE 4096

/* Input specification for each (uri, uuid, unix_socket) mapping */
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

/* Active bidirectional bridge context */
typedef struct BridgePair {
    ConnNode *conn_node;
    virStreamPtr st;
    int unix_fd;
    int fd_watch;
    int stream_cb_active;
    int closing;

    /* Staging buffer: libvirt stream -> unix socket */
    char to_sock_buf[BUF_SIZE];
    size_t to_sock_len;
    size_t to_sock_off;

    /* Staging buffer: unix socket -> libvirt stream */
    char to_stream_buf[BUF_SIZE];
    size_t to_stream_len;
    size_t to_stream_off;

    struct BridgePair *next;
} BridgePair;

static ConnNode *g_conns = NULL;
static BridgePair *g_pairs = NULL;
static int g_active_pairs = 0;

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

/* --- Event Mask Recalculation (Backpressure Control) --- */

static void update_watches(BridgePair *p) {
    if (p->closing) return;

    int stream_events = 0;
    /* Read from stream only if to_sock_buf is empty */
    if (p->to_sock_len == 0) {
        stream_events |= VIR_STREAM_EVENT_READABLE;
    }
    /* Write to stream only if to_stream_buf has pending data */
    if (p->to_stream_len > p->to_stream_off) {
        stream_events |= VIR_STREAM_EVENT_WRITABLE;
    }
    virStreamEventUpdateCallback(p->st, stream_events);

    int fd_events = 0;
    /* Read from unix socket only if to_stream_buf is empty */
    if (p->to_stream_len == 0) {
        fd_events |= VIR_EVENT_HANDLE_READABLE;
    }
    /* Write to unix socket only if to_sock_buf has pending data */
    if (p->to_sock_len > p->to_sock_off) {
        fd_events |= VIR_EVENT_HANDLE_WRITABLE;
    }
    virEventUpdateHandle(p->fd_watch, fd_events);
}

/* --- Cleanup --- */

static void destroy_pair(BridgePair *p) {
    if (!p || p->closing) return;
    p->closing = 1;

    if (p->fd_watch >= 0) {
        virEventRemoveHandle(p->fd_watch);
        p->fd_watch = -1;
    }
    if (p->unix_fd >= 0) {
        close(p->unix_fd);
        p->unix_fd = -1;
    }
    if (p->stream_cb_active && p->st) {
        virStreamEventRemoveCallback(p->st);
        p->stream_cb_active = 0;
    }
    if (p->st) {
        virStreamAbort(p->st);
        virStreamFree(p->st);
        p->st = NULL;
    }

    BridgePair **pp = &g_pairs;
    while (*pp && *pp != p) pp = &(*pp)->next;
    if (*pp) *pp = p->next;

    release_conn(p->conn_node);
    free(p);
    g_active_pairs--;
}

/* --- Libvirt Stream Callback --- */

static void on_stream_event(virStreamPtr st, int events, void *opaque) {
    BridgePair *p = (BridgePair *)opaque;

    if (events & (VIR_STREAM_EVENT_ERROR | VIR_STREAM_EVENT_HANGUP)) {
        destroy_pair(p);
        return;
    }

    /* Flush buffered Unix socket data into libvirt stream */
    if ((events & VIR_STREAM_EVENT_WRITABLE) && p->to_stream_len > p->to_stream_off) {
        int sent = virStreamSend(st,
                                 p->to_stream_buf + p->to_stream_off,
                                 p->to_stream_len - p->to_stream_off);
        if (sent > 0) {
            p->to_stream_off += sent;
            if (p->to_stream_off == p->to_stream_len) {
                p->to_stream_off = p->to_stream_len = 0;
            }
        } else if (sent != -2) {
            destroy_pair(p);
            return;
        }
    }

    /* Read from libvirt stream into staging buffer */
    if ((events & VIR_STREAM_EVENT_READABLE) && p->to_sock_len == 0) {
        int got = virStreamRecv(st, p->to_sock_buf, sizeof(p->to_sock_buf));
        if (got > 0) {
            p->to_sock_len = got;
            p->to_sock_off = 0;
            /* Attempt immediate write to Unix socket to avoid extra event turn */
            ssize_t w = write(p->unix_fd, p->to_sock_buf, p->to_sock_len);
            if (w > 0) {
                p->to_sock_off += w;
                if (p->to_sock_off == p->to_sock_len) {
                    p->to_sock_off = p->to_sock_len = 0;
                }
            } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                destroy_pair(p);
                return;
            }
        } else if (got != -2) {
            /* 0 = console EOF, -1 = stream error */
            destroy_pair(p);
            return;
        }
    }

    update_watches(p);
}

/* --- Unix Socket Callback --- */

static void on_unix_fd_event(int watch, int fd, int events, void *opaque) {
    (void)watch;
    BridgePair *p = (BridgePair *)opaque;

    if (events & (VIR_EVENT_HANDLE_ERROR | VIR_EVENT_HANDLE_HANGUP)) {
        destroy_pair(p);
        return;
    }

    /* Flush buffered libvirt stream data into Unix socket */
    if ((events & VIR_EVENT_HANDLE_WRITABLE) && p->to_sock_len > p->to_sock_off) {
        ssize_t sent = write(fd,
                             p->to_sock_buf + p->to_sock_off,
                             p->to_sock_len - p->to_sock_off);
        if (sent > 0) {
            p->to_sock_off += sent;
            if (p->to_sock_off == p->to_sock_len) {
                p->to_sock_off = p->to_sock_len = 0;
            }
        } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            destroy_pair(p);
            return;
        }
    }

    /* Read from Unix socket into staging buffer */
    if ((events & VIR_EVENT_HANDLE_READABLE) && p->to_stream_len == 0) {
        ssize_t got = read(fd, p->to_stream_buf, sizeof(p->to_stream_buf));
        if (got > 0) {
            p->to_stream_len = got;
            p->to_stream_off = 0;
            /* Attempt immediate send to libvirt stream */
            int s = virStreamSend(p->st, p->to_stream_buf, p->to_stream_len);
            if (s > 0) {
                p->to_stream_off += s;
                if (p->to_stream_off == p->to_stream_len) {
                    p->to_stream_off = p->to_stream_len = 0;
                }
            } else if (s != -2) {
                destroy_pair(p);
                return;
            }
        } else if (got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            /* 0 = Unix socket closed by peer */
            destroy_pair(p);
            return;
        }
    }

    update_watches(p);
}

/* --- Setup Single Pair --- */

int add_console_bridge(const ConsoleMapping *m) {
    ConnNode *cnode = get_or_open_conn(m->libvirt_uri);
    if (!cnode) return -1;

    virDomainPtr dom = virDomainLookupByUUIDString(cnode->conn, m->uuid);
    if (!dom) {
        fprintf(stderr, "UUID %s not found on %s: %s\n",
                m->uuid, m->libvirt_uri, virGetLastErrorMessage());
        release_conn(cnode);
        return -1;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        perror("socket");
        virDomainFree(dom);
        release_conn(cnode);
        return -1;
    }

    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, m->unix_sock, sizeof(addr.sun_path) - 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 && errno != EINPROGRESS) {
        perror("connect");
        close(fd);
        virDomainFree(dom);
        release_conn(cnode);
        return -1;
    }

    virStreamPtr st = virStreamNew(cnode->conn, VIR_STREAM_NONBLOCK);
    if (!st) {
        close(fd);
        virDomainFree(dom);
        release_conn(cnode);
        return -1;
    }

    /* Use VIR_DOMAIN_CONSOLE_FORCE if another client might hold the console */
    if (virDomainOpenConsole(dom, m->dev_name, st, VIR_DOMAIN_CONSOLE_SAFE) < 0) {
        fprintf(stderr, "virDomainOpenConsole failed for %s: %s\n",
                m->uuid, virGetLastErrorMessage());
        virStreamFree(st);
        close(fd);
        virDomainFree(dom);
        release_conn(cnode);
        return -1;
    }
    virDomainFree(dom);

    BridgePair *p = calloc(1, sizeof(BridgePair));
    p->conn_node = cnode;
    p->st = st;
    p->unix_fd = fd;
    p->fd_watch = -1;

    if (virStreamEventAddCallback(st, VIR_STREAM_EVENT_READABLE, on_stream_event, p, NULL) < 0) {
        destroy_pair(p);
        return -1;
    }
    p->stream_cb_active = 1;

    p->fd_watch = virEventAddHandle(fd, VIR_EVENT_HANDLE_READABLE, on_unix_fd_event, p, NULL);
    if (p->fd_watch < 0) {
        destroy_pair(p);
        return -1;
    }

    p->next = g_pairs;
    g_pairs = p;
    g_active_pairs++;
    return 0;
}

int main(void) {
    /* Must be called before virConnectOpen() */
    if (virEventRegisterDefaultImpl() < 0) {
        fprintf(stderr, "Failed to register libvirt event loop\n");
        return 1;
    }
    ConsoleMapping inputs[] = {
        { "qemu:///system",           "550e8400-e29b-41d4-a716-446655440000", NULL, "/tmp/vm1.sock" },
        { "qemu:///system",           "550e8400-e29b-41d4-a716-446655440001", NULL, "/tmp/vm2.sock" },
        { "qemu+ssh://host2/system",  "6ba7b810-9dad-11d1-80b4-00c04fd430c8", NULL, "/tmp/vm3.sock" },
    };
    size_t count = sizeof(inputs) / sizeof(inputs);
    for (size_t i = 0; i < count; i++) {
        add_console_bridge(&inputs[i]);
    }
    /* Single-threaded event loop driving all streams and Unix sockets */
    while (g_active_pairs > 0) {
        if (virEventRunDefaultImpl() < 0) {
            fprintf(stderr, "Event loop error: %s\n", virGetLastErrorMessage());
            break;
        }
    }
    return 0;
}
