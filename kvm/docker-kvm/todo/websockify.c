#include "utils.h"
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#define MAX_CONNS   FD_SETSIZE /* (typically 1024) */
#define BUF_SIZE    8192
struct {
    char token[PATH_MAX];
    char ip_str[46];
    int port;
    int trace_level;
} g_env = {
    .ip_str = "127.0.0.1",
    .port = 18080,
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="hl:p:t:";
struct option opt_long[] = {
    { "listen",  required_argument, NULL, 'l' },
    { "port",    required_argument, NULL, 'p' },
    { "token",   required_argument, NULL, 't' },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, /* values > 255 */
    { 0, 0, 0, 0 }
};
static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "    -t|--token  * <dir> token directory\n"
        "    -l|--listen   <ip str> listen ip, default 127.0.0.1\n"
        "    -p|--port     <int> listen port, default 18080\n"
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 'p': g_env.port = strtol(optarg, NULL, 10); break;
            case 't': snprintf(g_env.token, ARRAY_LEN(g_env.token), "%s", optarg); break;
            case 'h':
                usage(argv[0]); exit(0);
            case 256:
                fprintf(stdout, "version\n");
                exit(0);
            default:
                usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
static bool read_file(const char *path, char *buf, size_t sz) {
    if(!buf || sz<=1) return false;
    FILE *f = fopen(path, "r");
    if(!f) { buf[0] = '\0'; return false; }
    size_t n = fread(buf, 1, sz - 1, f);
    if(ferror(f)) n = 0;
    fclose(f);
    buf[n] = '\0';
    return (n>0);
}
static inline bool is_valid_uuid(const char *str, size_t len) {
    if (!str || len != 36) return false;
    for (size_t i = 0; i < 36; i++) {
        unsigned char c = (unsigned char)str[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') { return false; }
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }
    return true;
}
struct uri_slice { const char *ptr; size_t len; };
static bool uri_get_query(const char *uri, struct uri_slice *query) {
    if (!uri || !query) { return false; }
    const char *p = strchr(uri, '?');
    if (!p) { return false; }
    p++;
    const char *end = strchr(p, '#');
    if (!end) { end = p + strlen(p); }
    query->ptr = p;
    query->len = (size_t)(end - p);
    return true;
}
static bool uri_query_get(struct uri_slice query, const char *key, struct uri_slice *value) {
    if (!key || !value) { return false; }
    const char *p = query.ptr;
    const char *end = p + query.len;
    size_t key_len = strlen(key);
    while (p < end) {
        const char *pair_end = memchr(p, '&', end - p);
        if (!pair_end) { pair_end = end; }
        const char *eq = memchr(p, '=', pair_end - p);
        if (eq) {
            if ((size_t)(eq - p) == key_len && memcmp(p, key, key_len) == 0) {
                value->ptr = eq + 1;
                value->len = (size_t)(pair_end - eq - 1);
                return true;
            }
        } else {
            if ((size_t)(pair_end - p) == key_len && memcmp(p, key, key_len) == 0) {
                value->ptr = pair_end;
                value->len = 0;
                return true;
            }
        }
        p = pair_end + 1;
    }
    return false;
}

/* 59c18ffe-e91b-46ca-9075-06f105c0adf6: unix_socket:/tmp/.display.59c18ffe-e91b-46ca-9075-06f105c0adf6 */
static bool resolve_socket_path(const char *uri, char *unix_path, size_t len) {
    char buf[4096], path[PATH_MAX];
    struct uri_slice query, value;
    if (!uri_get_query(uri, &query)) { log_error("uri [%s]", uri); return false; }
    if (!uri_query_get(query, "token", &value)) { log_error("uri [%s] no token", uri); return false; }
    log_debug("uri [%s] token[%.*s]", uri, (int)value.len, value.ptr);
    if (!is_valid_uuid(value.ptr, value.len)) { log_error("uri [%s] uuid not valid", uri); return false; }
    snprintf(path, sizeof(path), "%s/%.*s", g_env.token, (int)value.len, value.ptr);
    if (!read_file(path, buf, sizeof(buf))) { log_error("uri [%s], %s", uri, path); return false; }
    char proto[16], file[256], key[256];
    if (sscanf(buf, " %255[^:]: %16[^:]: %255s", key, proto, file) != 3) { log_error("uri [%s], %s", uri, buf); return false; }
    snprintf(unix_path, len, "%s", file);
    log_debug("unix-path [%s]", unix_path);
    return true;
}
typedef struct {
    int client_fd;
    int backend_fd;
    enum { STATE_HANDSHAKE, STATE_TUNNEL } state;
    char buf[BUF_SIZE];
    size_t buf_len;
} session_t;
static session_t sessions[MAX_CONNS];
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
/* non blocking */
#include <string.h>
static inline int create_tcp_server(const char *addr, int port, int backlog) {
    int srv_sock;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_addr.s_addr = inet_addr(addr), .sin_port = htons(port) };
    if((srv_sock = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0))<0) return -1;
    setsockopt(srv_sock, SOL_SOCKET, SO_REUSEADDR, (void *)&(int){1}, sizeof(int));
    if(bind(srv_sock,(struct sockaddr*)&sa,sizeof(sa))<0 || listen(srv_sock, backlog)<0) {
        fprintf(stderr, "create socket %s", strerror(errno));
        close(srv_sock);
        return -1;
    }
    return srv_sock;
}
static inline int connect_unix_socket(const char *socket_path) {
    int unix_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (unix_fd < 0) { return -1; }
    struct sockaddr_un addr = { .sun_family = AF_UNIX, };
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);
    if(connect(unix_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fprintf(stderr, "connect socket %s, %s", socket_path, strerror(errno));
        close(unix_fd);
        return -1;
    }
    return unix_fd;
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
    if (!contains_header_ci(s->buf, "Upgrade: websocket") || !contains_header_ci(s->buf, "Sec-WebSocket-Key:")) {
        send_http_error(s->client_fd, "426 Upgrade Required");
        return -1;
    }
    /* 3. Match URI to Unix Domain Socket */
    char sock_path[PATH_MAX];
    if (!resolve_socket_path(uri, sock_path, sizeof(sock_path))) {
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
    fprintf(stderr, "[WS PROXY] %s -> unix:%s\n", uri, sock_path);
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
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    if (strlen(g_env.token) == 0) { usage(argv[0]); exit(1); }
    log_info("start");
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < MAX_CONNS; i++) {
        sessions[i].client_fd = -1;
        sessions[i].backend_fd = -1;
    }
    int listen_fd = create_tcp_server(g_env.ip_str, g_env.port, 128);
    if (listen_fd< 0) {
        perror("create_tcp_server");
        return 1;
    }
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
            int cfd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK);
            if (cfd >= 0) {
                if (cfd >= MAX_CONNS) {
                    send_http_error(cfd, "503 Service Unavailable");
                    close(cfd);
                } else {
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
                int rc = (sessions[i].state == STATE_HANDSHAKE) ? handle_ws_handshake(i) : relay_ws_frames(cfd, bfd);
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
