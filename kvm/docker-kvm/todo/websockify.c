#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>

#include <stdio.h>
#include <getopt.h>
#include <string.h>
#include <stdlib.h>
#include "utils.h"
#define MAX_SESSIONS 256
#define MAX_HTTP_HDR 4096
#define BUF_CAP      65536
#define WS_GUID      "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

struct {
    char ip_str[46];
    int port;
    char socket_path[PATH_MAX];
    int trace_level;
} g_env = {
    .ip_str = "127.0.0.1",
    .port = 18080,
    .socket_path = "",
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="hl:p:u:";
struct option opt_long[] = {
    { "listen",  required_argument, NULL, 'l' },
    { "port",    required_argument, NULL, 'p' },
    { "sock",    required_argument, NULL, 'u' },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, /* values > 255 */
    { 0, 0, 0, 0 }
};
static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "    -l|--listen   <ip str> listen ip, default 127.0.0.1\n"
        "    -p|--port     <int>    listen port, default 18080\n"
        "    -u|--sock  *  <path>   unix socket forward to\n" 
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 'l': snprintf(g_env.ip_str, ARRAY_LEN(g_env.ip_str), "%s", optarg); break;
            case 'p': g_env.port = strtol(optarg, NULL, 10); break;
            case 'u': snprintf(g_env.socket_path, ARRAY_LEN(g_env.socket_path), "%s", optarg); break;
            case 'h': usage(argv[0]); exit(0);
            case 256: fprintf(stdout, "version\n"); exit(0);
            default:  usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
/* non blocking */
static inline int create_tcp_server(const char *addr, int port, int backlog) {
    int srv_sock;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_addr.s_addr = inet_addr(addr), .sin_port = htons(port) };
    if((srv_sock = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0))<0) return -1;
    setsockopt(srv_sock, SOL_SOCKET, SO_REUSEADDR, (void *)&(int){1}, sizeof(int));
    if(bind(srv_sock,(struct sockaddr*)&sa,sizeof(sa))<0 || listen(srv_sock, backlog)<0) {
        log_error("create socket %s", strerror(errno));
        close(srv_sock);
        return -1;
    }
    return srv_sock;
}
#include <sys/un.h>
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
typedef struct {
    enum { ST_HANDSHAKE, ST_CONNECT, ST_DATA } state:2;
    unsigned active:1;
    unsigned in_fragment:1;
    int ws_fd;
    int sock_fd;
    uint8_t ws_buf[BUF_CAP];   size_t ws_ready_len, ws_total_len;
    uint8_t sock_buf[BUF_CAP]; size_t sock_buf_len;
} session_t;
static session_t sessions[MAX_SESSIONS];
static void close_session(session_t *s) {
    if (!s->active) return;
    if (s->ws_fd >= 0) close(s->ws_fd);
    if (s->sock_fd >= 0) close(s->sock_fd);
    memset(s, 0, sizeof(*s));
    s->ws_fd = s->sock_fd = -1;
}
/* --- Non-blocking HTTP Upgrade Parser --- */
void sha1(const uint8_t *data, size_t len, uint8_t hash[20]);
void base64_encode(const uint8_t *in, size_t len, char *out);
static int process_handshake(session_t *s) {
    s->ws_buf[s->ws_total_len] = '\0';
    char *hdr_end = strstr((char *)s->ws_buf, "\r\n\r\n");
    if (!hdr_end) return (s->ws_total_len >= MAX_HTTP_HDR) ? -1 : 0; // Wait for more bytes
    size_t consumed = (hdr_end - (char *)s->ws_buf) + 4;
    char *key = strstr((char *)s->ws_buf, "Sec-WebSocket-Key:");
    if (!key) return -1;
    key += 18;
    while (*key == ' ') key++;
    char *key_end = strpbrk(key, "\r\n");
    if (!key_end) return -1;
    *key_end = '\0';
    char combined[256], accept_key[32];
    uint8_t hash[20];
    snprintf(combined, sizeof(combined), "%s%s", key, WS_GUID);
    sha1((uint8_t *)combined, strlen(combined), hash);
    base64_encode(hash, 20, accept_key);
    int resp_len = snprintf((char *)s->sock_buf, sizeof(s->sock_buf),
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: %s\r\n\r\n", accept_key);
    s->sock_buf_len = resp_len;
    // Shift any pipelined WebSocket frame bytes after \r\n\r\n
    memmove(s->ws_buf, s->ws_buf + consumed, s->ws_total_len - consumed);
    s->ws_total_len -= consumed;
    s->ws_ready_len = 0;
    s->sock_fd = connect_unix_socket(g_env.socket_path);
    if (s->sock_fd < 0) return -1;
    s->state = ST_CONNECT;
    return 0;
}
/* --- Non-blocking RFC 6455 Frame Parser (WS -> SOCK) --- */
static int parse_ws_frames(session_t *s) {
    while (s->ws_total_len - s->ws_ready_len >= 2) {
        uint8_t *frm = s->ws_buf + s->ws_ready_len;
        size_t unparsed = s->ws_total_len - s->ws_ready_len;
        uint8_t fin    = (frm[0] & 0x80) != 0;
        uint8_t opcode = frm[0] & 0x0F;
        uint8_t masked = frm[1] & 0x80;
        uint64_t len   = frm[1] & 0x7F;
        size_t hdr_len = 2;
        if (len == 126) {
            if (unparsed < 4) return 0;
            len = (frm[2] << 8) | frm[3];
            hdr_len = 4;
        } else if (len == 127) {
            if (unparsed < 10) return 0;
            len = 0;
            for (int i = 0; i < 8; i++) len = (len << 8) | frm[2 + i];
            hdr_len = 10;
        }
        size_t mask_off = hdr_len;
        if (masked) hdr_len += 4;
        if (len > BUF_CAP - 16) return -1;
        if (unparsed < hdr_len + len) return 0; // Incomplete frame
        // Fragmentation state validation (RFC 6455)
        if (opcode >= 0x8) {
            if (!fin || len > 125) return -1; // Control frames cannot be fragmented
        } else if (opcode == 0x0) {
            if (!s->in_fragment) return -1;   // Continuation without initial fragment
            if (fin) s->in_fragment = 0;
        } else if (opcode == 0x1 || opcode == 0x2) {
            if (s->in_fragment) return -1;    // New message before previous finished
            if (!fin) s->in_fragment = 1;
        } else {
            return -1;
        }
        uint8_t *payload = frm + hdr_len;
        if (masked) {
            uint8_t *mask = frm + mask_off;
            for (uint64_t i = 0; i < len; i++) payload[i] ^= mask[i % 4];
        }
        size_t frame_total = hdr_len + len;
        if (opcode == 0x8) return -1; // Close frame
        if (opcode == 0x9) {          // Ping -> Queue Pong in sock_buf
            if (s->sock_buf_len + 2 + len > BUF_CAP) return -1;
            s->sock_buf[s->sock_buf_len++] = 0x8A;
            s->sock_buf[s->sock_buf_len++] = (uint8_t)len;
            memcpy(s->sock_buf + s->sock_buf_len, payload, len);
            s->sock_buf_len += len;
            memmove(frm, frm + frame_total, unparsed - frame_total);
            s->ws_total_len -= frame_total;
        } else if (opcode == 0xA) {   // Unsolicited Pong -> Strip
            memmove(frm, frm + frame_total, unparsed - frame_total);
            s->ws_total_len -= frame_total;
        } else {                      // Data/Continuation -> Strip header in-place
            memmove(frm, payload, unparsed - hdr_len);
            s->ws_ready_len += len;
            s->ws_total_len -= hdr_len;
        }
    }
    return 0;
}
static int flush_buf(int fd, uint8_t *buf, size_t *ready_len, size_t *total_len) {
    if (*ready_len == 0) return 0;
    ssize_t n = send(fd, buf, *ready_len, 0);
    if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
    memmove(buf, buf + n, *total_len - n);
    *ready_len -= n;
    *total_len -= n;
    return 0;
}
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    if (strlen(g_env.socket_path) == 0) { usage(argv[0]); exit(1); }
    signal(SIGPIPE, SIG_IGN);
    int srv_fd = create_tcp_server(g_env.ip_str, g_env.port, 128);
    if (srv_fd< 0) { return 1; }
    log_info("listening on ws://%s:%d -> %s", g_env.ip_str, g_env.port, g_env.socket_path);
    struct pollfd pfds[1 + MAX_SESSIONS * 2];
    int pfd_sess[1 + MAX_SESSIONS * 2];
    for (;;) {
        int nfds = 0;
        pfds[nfds] = (struct pollfd){.fd = srv_fd, .events = POLLIN};
        pfd_sess[nfds++] = -1;
        for (int i = 0; i < MAX_SESSIONS; i++) {
            session_t *s = &sessions[i];
            if (!s->active) continue;
            short ws_ev = 0;
            if (s->ws_total_len < BUF_CAP - 1) ws_ev |= POLLIN;
            if (s->sock_buf_len > 0)           ws_ev |= POLLOUT;
            pfds[nfds] = (struct pollfd){.fd = s->ws_fd, .events = ws_ev};
            pfd_sess[nfds++] = i;
            if (s->sock_fd >= 0) {
                short tcp_ev = 0;
                if (s->state == ST_CONNECT) {
                    tcp_ev = POLLOUT;
                } else {
                    if (s->sock_buf_len + 4 < BUF_CAP) tcp_ev |= POLLIN;
                    if (s->ws_ready_len > 0)           tcp_ev |= POLLOUT;
                }
                pfds[nfds] = (struct pollfd){.fd = s->sock_fd, .events = tcp_ev};
                pfd_sess[nfds++] = i;
            }
        }
        if (poll(pfds, nfds, -1) < 0) {
            if (errno == EINTR) continue;
            log_error("pool %s", strerror(errno));
            break;
        }
        // 1. Accept new WebSocket clients
        if (pfds[0].revents & POLLIN) {
            while (1) {
                int cfd = accept4(srv_fd, NULL, NULL, SOCK_NONBLOCK);
                if (cfd < 0) break;
                int slot = -1;
                for (int i = 0; i < MAX_SESSIONS; i++) {
                    if (!sessions[i].active) { slot = i; break; }
                }
                if (slot < 0) { close(cfd); continue; }
                sessions[slot] = (session_t){ .active = 1, .state = ST_HANDSHAKE, .ws_fd = cfd, .sock_fd = -1 };
            }
        }
        // 2. Service active sessions
        for (int p = 1; p < nfds; p++) {
            if (pfds[p].revents == 0) continue;
            session_t *s = &sessions[pfd_sess[p]];
            if (!s->active) continue;
            int fd = pfds[p].fd;
            short rev = pfds[p].revents;
            if (rev & (POLLERR | POLLNVAL)) { close_session(s); continue; }
            if (fd == s->ws_fd) {
                if (rev & POLLIN) {
                    ssize_t n = recv(s->ws_fd, s->ws_buf + s->ws_total_len, BUF_CAP - 1 - s->ws_total_len, 0);
                    if (n <= 0) {
                        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                            close_session(s); continue;
                        }
                    } else {
                        s->ws_total_len += n;
                        if (s->state == ST_HANDSHAKE && process_handshake(s) < 0) {
                            close_session(s); continue;
                        }
                        if (s->state == ST_DATA && parse_ws_frames(s) < 0) {
                            close_session(s); continue;
                        }
                    }
                }
                if ((rev & POLLOUT) && flush_buf(s->ws_fd, s->sock_buf, &s->sock_buf_len, &s->sock_buf_len) < 0) {
                    close_session(s); continue;
                }
                if (rev & POLLHUP) { close_session(s); continue; }
            } else if (fd == s->sock_fd) {
                if (s->state == ST_CONNECT && (rev & POLLOUT)) {
                    int err = 0; socklen_t len = sizeof(err);
                    if (getsockopt(s->sock_fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
                        close_session(s); continue;
                    }
                    s->state = ST_DATA;
                    if (parse_ws_frames(s) < 0) { close_session(s); continue; }
                }
                if (s->state == ST_DATA && (rev & POLLIN)) {
                    size_t avail = BUF_CAP - s->sock_buf_len;
                    if (avail > 4) {
                        size_t max_read = avail - 4;
                        if (max_read > 65535) max_read = 65535;
                        uint8_t *dst = s->sock_buf + s->sock_buf_len;
                        ssize_t n = recv(s->sock_fd, dst + 4, max_read, 0);
                        if (n <= 0) {
                            if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) { close_session(s); continue; }
                        } else if (n <= 125) {
                            dst[2] = 0x82; dst[3] = (uint8_t)n;
                            memmove(dst, dst + 2, n + 2);
                            s->sock_buf_len += n + 2;
                        } else {
                            dst[0] = 0x82; dst[1] = 126;
                            dst[2] = (n >> 8) & 0xFF; dst[3] = n & 0xFF;
                            s->sock_buf_len += n + 4;
                        }
                    }
                }
                if (s->state == ST_DATA && (rev & POLLOUT) && flush_buf(s->sock_fd, s->ws_buf, &s->ws_ready_len, &s->ws_total_len) < 0) {
                    close_session(s); continue;
                }
                if (rev & POLLHUP) { close_session(s); continue; }
            }
        }
    }
    close(srv_fd);
    return 0;
}
void sha1(const uint8_t *data, size_t len, uint8_t hash[20]) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    size_t new_len = len + 1;
    while (new_len % 64 != 56) new_len++;
    uint8_t *msg = calloc(new_len + 8, 1);
    memcpy(msg, data, len);
    msg[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) msg[new_len + i] = (bits >> ((7 - i) * 8)) & 0xFF;
    for (size_t off = 0; off < new_len + 8; off += 64) {
        uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 16; i++)
            w[i] = (msg[off + i*4] << 24) | (msg[off + i*4 + 1] << 16) | (msg[off + i*4 + 2] << 8) | msg[off + i*4 + 3];
        for (int i = 16; i < 80; i++) {
            uint32_t v = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16];
            w[i] = (v << 1) | (v >> 31);
        }
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else             { f = b ^ c ^ d;            k = 0xCA62C1D6; }
            uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    free(msg);
    for (int i = 0; i < 5; i++) {
        hash[i*4] = (h[i] >> 24) & 0xFF; hash[i*4+1] = (h[i] >> 16) & 0xFF;
        hash[i*4+2] = (h[i] >> 8) & 0xFF; hash[i*4+3] = h[i] & 0xFF;
    }
}
void base64_encode(const uint8_t *in, size_t len, char *out) {
    const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i = 0, j = 0;
    while (i < len) {
        uint32_t a = i < len ? in[i++] : 0;
        uint32_t b = i < len ? in[i++] : 0;
        uint32_t c = i < len ? in[i++] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;
        out[j++] = tbl[(triple >> 18) & 0x3F];
        out[j++] = tbl[(triple >> 12) & 0x3F];
        out[j++] = (i > len + 1) ? '=' : tbl[(triple >> 6) & 0x3F];
        out[j++] = (i > len)     ? '=' : tbl[triple & 0x3F];
    }
    out[j] = '\0';
}
