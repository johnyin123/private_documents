#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#define LISTEN_PORT 8080
#define MAX_CONNS   256   /* Keep well under FD_SETSIZE (typically 1024) */
#define BUF_SIZE    8192
typedef struct {
    const char *uri_prefix;
    const char *sock_path;
} route_t;
/* URI -> Unix Domain Socket routing table */
static const route_t ROUTES[] = {
    { "/app1", "/tmp/app1.sock" },
    { "/app2", "/tmp/app2.sock" },
    { NULL, NULL }
};
typedef enum {
    STATE_HANDSHAKE,
    STATE_TUNNEL
} conn_state_t;
typedef struct {
    int client_fd;
    int backend_fd;
    conn_state_t state;
    char buf[BUF_SIZE];
    size_t buf_len;
} session_t;
static session_t sessions[MAX_CONNS];
static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
/* Case-insensitive substring search for HTTP header validation */
static int contains_header_ci(const char *headers, const char *needle) {
    size_t nlen = strlen(needle);
    for (const char *p = headers; *p != '\0'; p++) {
        if (strncasecmp(p, needle, nlen) == 0) {
            return 1;
        }
    }
    return 0;
}
static const char *resolve_socket_path(const char *uri) {
    for (int i = 0; ROUTES[i].uri_prefix != NULL; i++) {
        size_t len = strlen(ROUTES[i].uri_prefix);
        if (strncmp(uri, ROUTES[i].uri_prefix, len) == 0 &&
            (uri[len] == '\0' || uri[len] == '/' || uri[len] == '?')) {
            return ROUTES[i].sock_path;
        }
    }
    return NULL;
}
static int connect_unix_socket(const char *path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (fd >= FD_SETSIZE) {
        close(fd);
        return -1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    set_nonblocking(fd);
    return fd;
}
static void close_session(int idx) {
    if (sessions[idx].client_fd >= 0) close(sessions[idx].client_fd);
    if (sessions[idx].backend_fd >= 0) close(sessions[idx].backend_fd);
    sessions[idx].client_fd = -1;
    sessions[idx].backend_fd = -1;
    sessions[idx].buf_len = 0;
}
static void send_http_error(int fd, const char *status) {
    char resp[256];
    int n = snprintf(resp, sizeof(resp), "HTTP/1.1 %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status);
    if (n > 0) write(fd, resp, (size_t)n);
}
/* Validate WebSocket Upgrade handshake, resolve UDS by URI, and forward request */
static int handle_ws_handshake(int idx) {
    session_t *s = &sessions[idx];
    ssize_t n = read(s->client_fd, s->buf + s->buf_len, sizeof(s->buf) - s->buf_len - 1);
    if (n <= 0) {
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        return -1;
    }
    s->buf_len += (size_t)n;
    s->buf[s->buf_len] = '\0';
    /* Wait for end of HTTP headers */
    if (strstr(s->buf, "\r\n\r\n") == NULL) {
        if (s->buf_len >= sizeof(s->buf) - 1) {
            send_http_error(s->client_fd, "431 Request Header Fields Too Large");
            return -1;
        }
        return 0;
    }
    /* 1. Verify GET method and extract URI */
    char method[16], uri[512];
    if (sscanf(s->buf, "%15s %511s", method, uri) != 2 || strcmp(method, "GET") != 0) {
        send_http_error(s->client_fd, "400 Bad Request");
        return -1;
    }
    /* 2. Enforce WebSocket Upgrade headers */
    if (!contains_header_ci(s->buf, "Upgrade: websocket") ||
        !contains_header_ci(s->buf, "Sec-WebSocket-Key:")) {
        send_http_error(s->client_fd, "426 Upgrade Required");
        return -1;
    }
    /* 3. Match URI to Unix Domain Socket */
    const char *sock_path = resolve_socket_path(uri);
    if (!sock_path) {
        send_http_error(s->client_fd, "404 Not Found");
        return -1;
    }
    int ufd = connect_unix_socket(sock_path);
    if (ufd < 0) {
        perror("connect_unix_socket");
        send_http_error(s->client_fd, "502 Bad Gateway");
        return -1;
    }
    /* 4. Forward raw HTTP/1.1 WebSocket Upgrade request to backend UDS */
    size_t sent = 0;
    while (sent < s->buf_len) {
        ssize_t w = write(ufd, s->buf + sent, s->buf_len - sent);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            close(ufd);
            return -1;
        }
        sent += (size_t)w;
    }
    printf("[WS PROXY] %s -> unix:%s\n", uri, sock_path);
    s->backend_fd = ufd;
    s->state = STATE_TUNNEL;
    s->buf_len = 0;
    return 0;
}
/* Transparent bidirectional relay for WebSocket frames (101 Switching Protocols + binary/text/ping/pong) */
static int relay_ws_frames(int src_fd, int dst_fd) {
    char tmp[BUF_SIZE];
    ssize_t n = read(src_fd, tmp, sizeof(tmp));
    if (n <= 0) {
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        return -1;
    }
    size_t sent = 0;
    while (sent < (size_t)n) {
        ssize_t w = write(dst_fd, tmp + sent, (size_t)n - sent);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < MAX_CONNS; i++) {
        sessions[i].client_fd = -1;
        sessions[i].backend_fd = -1;
    }
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    set_nonblocking(listen_fd);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(LISTEN_PORT);
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return 1;
    }
    if (listen(listen_fd, 128) < 0) {
        perror("listen");
        return 1;
    }
    printf("mux_master (POSIX select WS proxy) listening on TCP :%d...\n", LISTEN_PORT);
    fd_set readfds;
    while (1) {
        FD_ZERO(&readfds);
        FD_SET(listen_fd, &readfds);
        int max_fd = listen_fd;
        for (int i = 0; i < MAX_CONNS; i++) {
            int cfd = sessions[i].client_fd;
            int bfd = sessions[i].backend_fd;
            if (cfd >= 0) {
                FD_SET(cfd, &readfds);
                if (cfd > max_fd) max_fd = cfd;
            }
            if (bfd >= 0) {
                FD_SET(bfd, &readfds);
                if (bfd > max_fd) max_fd = bfd;
            }
        }
        if (select(max_fd + 1, &readfds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        /* Accept new incoming TCP clients */
        if (FD_ISSET(listen_fd, &readfds)) {
            int cfd = accept(listen_fd, NULL, NULL);
            if (cfd >= 0) {
                if (cfd >= FD_SETSIZE) {
                    send_http_error(cfd, "503 Service Unavailable");
                    close(cfd);
                } else {
                    set_nonblocking(cfd);
                    int slot = -1;
                    for (int i = 0; i < MAX_CONNS; i++) {
                        if (sessions[i].client_fd < 0) {
                            slot = i;
                            break;
                        }
                    }
                    if (slot >= 0) {
                        sessions[slot].client_fd = cfd;
                        sessions[slot].backend_fd = -1;
                        sessions[slot].state = STATE_HANDSHAKE;
                        sessions[slot].buf_len = 0;
                    } else {
                        send_http_error(cfd, "503 Service Unavailable");
                        close(cfd);
                    }
                }
            }
        }
        /* Service active WebSocket sessions */
        for (int i = 0; i < MAX_CONNS; i++) {
            int cfd = sessions[i].client_fd;
            int bfd = sessions[i].backend_fd;
            if (cfd < 0) continue;
            if (FD_ISSET(cfd, &readfds)) {
                int rc = (sessions[i].state == STATE_HANDSHAKE)
                             ? handle_ws_handshake(i)
                             : relay_ws_frames(cfd, bfd);
                if (rc < 0) {
                    close_session(i);
                    continue;
                }
            }
            /* Re-fetch backend_fd in case handle_ws_handshake just opened it */
            bfd = sessions[i].backend_fd;
            if (bfd >= 0 && FD_ISSET(bfd, &readfds)) {
                if (relay_ws_frames(bfd, cfd) < 0) {
                    close_session(i);
                }
            }
        }
    }
    close(listen_fd);
    return 0;
}
