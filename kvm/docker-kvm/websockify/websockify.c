#define G_ENV_DEF
#include "websockify.h"
#include "misc.h"
#include <libwebsockets.h>
#include <string.h>
#include <stdlib.h>
#define WS_SPICE_PROTO  "binary"
#define WS_PROTO        "ws-proxy"
#define RAW_PROTO       "unix-raw"

#include "ringbuffer.h"
#define MAX_QUEUE_BYTES (4 * 1024 * 1024) /* 4 MB max queued per direction */
typedef struct {
    struct lws *ws_wsi;
    struct lws *unix_wsi;
    char w2u[MAX_QUEUE_BYTES];
    struct ringbuffer ws_to_unix;
    char u2w[MAX_QUEUE_BYTES];
    struct ringbuffer unix_to_ws;
    token_t backend;
} session_t;
static bool get_backend(const char *req, token_t *token) {
    const char *filename = lstrip_dup_chars(req, "/.");
    log_debug("req[%s], fn[%s]", req, filename);
    if (!filename) { return false; }
    int fd = open_file_safely(g_env.token_path, filename);
    if (fd<0) { return false; }
    int rc = lookup_websockify_token(fd, filename, token);
    close(fd);
    return rc > 0;
}
/* 1. WebSocket Server Protocol Callback */
static int on_ws(struct lws *wsi, enum lws_callback_reasons reason, void *user, void *in, size_t len) {
    session_t *sess = user;
    switch (reason) {
        case LWS_CALLBACK_ESTABLISHED:
            memset(sess, 0, sizeof(*sess));
            sess->ws_wsi = wsi;
            if (!rb_create(&sess->ws_to_unix, sess->w2u, sizeof(sess->w2u))) { return -1; };
            if (!rb_create(&sess->unix_to_ws, sess->u2w, sizeof(sess->u2w))) { return -1; };
            // if (lws_hdr_copy(wsi, uri, sizeof(uri), WSI_TOKEN_GET_URI) <= 0) { return -1; }
            char val[512];
            if (lws_get_urlarg_by_name_safe(wsi, "token=", val, sizeof(val)) <= 0) { return -1; }
            if (!get_backend(val, &(sess->backend))) { return -1; }
            // Connect to the Unix Domain Socket in RAW mode
            struct lws_client_connect_info ccinfo = {0};
            ccinfo.context = lws_get_context(wsi);
            ccinfo.vhost = lws_get_vhost(wsi);
            if (sess->backend.is_unix) {
                log_debug("Backend UNIX %s", sess->backend.host);
                ccinfo.address = sess->backend.host;
                ccinfo.host = sess->backend.host;
                ccinfo.port = 0;
            } else {
                log_debug("Backend tcp %s:%d", sess->backend.host, sess->backend.port);
                ccinfo.address = sess->backend.host;
                ccinfo.port = sess->backend.port;
            }
            ccinfo.method = "RAW";
            ccinfo.protocol = RAW_PROTO;
            ccinfo.local_protocol_name = RAW_PROTO;
            ccinfo.opaque_user_data = sess;
            if ((sess->unix_wsi = lws_client_connect_via_info(&ccinfo)) == NULL) {
                log_debug("client_connect_via_info failed");
                return -1;
            }
            break;
        case LWS_CALLBACK_RECEIVE: 
            if (!sess || !sess->unix_wsi) { return -1; }
            if (rb_put(&sess->ws_to_unix, in, len) != len) {
                log_error("ws_to_backend queue full or OOM");
                return -1;
            }
            lws_callback_on_writable(sess->unix_wsi);
            break;
        case LWS_CALLBACK_SERVER_WRITEABLE:
            if (!sess) break;
            while (!rb_is_empty(&sess->unix_to_ws) && !lws_send_pipe_choked(wsi)) {
                size_t l;
                unsigned char buff[4096];
                if ((l = rb_peek(&sess->unix_to_ws, 0, buff + LWS_PRE, sizeof(buff) - LWS_PRE))>0) {
                    int m = lws_write(wsi, buff + LWS_PRE, l, LWS_WRITE_BINARY);
                    if (m < 0) { return -1; }
                    rb_drop(&sess->unix_to_ws, m);
                }
            }
            if (!rb_is_empty(&sess->unix_to_ws)) {
                lws_callback_on_writable(wsi);
            }
            break;
        case LWS_CALLBACK_CLOSED:
            if (sess) {
                sess->ws_wsi = NULL;
                if (sess->unix_wsi) {
                    lws_set_opaque_user_data(sess->unix_wsi, NULL);
                    lws_set_timeout(sess->unix_wsi, PENDING_TIMEOUT_CLOSE_SEND, LWS_TO_KILL_ASYNC);
                    sess->unix_wsi = NULL;
                }
            }
            break;
        default:
            break;
    }
    return 0;
}
/* 2. RAW Unix Socket Client Protocol Callback */
static int on_raw(struct lws *wsi, enum lws_callback_reasons reason, void *user, void *in, size_t len) {
    UNUSED(user);
    session_t *sess = lws_get_opaque_user_data(wsi);
    switch (reason) {
        case LWS_CALLBACK_RAW_ADOPT:
        case LWS_CALLBACK_RAW_CONNECTED:
            if (sess) {
                if (!rb_is_empty(&sess->ws_to_unix)) {
                    lws_callback_on_writable(wsi);
                }
            }
            break;
        case LWS_CALLBACK_RAW_RX:
            if (!sess || !sess->ws_wsi) { return -1; }
            if (rb_put(&sess->unix_to_ws, in, len) != len) {
                log_error("backend_to_ws queue full or OOM");
                return -1;
            }
            lws_callback_on_writable(sess->ws_wsi);
            break;
        case LWS_CALLBACK_CLIENT_WRITEABLE:
        case LWS_CALLBACK_RAW_WRITEABLE:
            if (!sess) break;
            while (!rb_is_empty(&sess->ws_to_unix) && !lws_send_pipe_choked(wsi)) {
                size_t l;
                unsigned char buff[4096];
                if ((l = rb_peek(&sess->ws_to_unix, 0, buff + LWS_PRE, sizeof(buff) - LWS_PRE))>0) {
                    int m = lws_write(wsi, buff + LWS_PRE, l, LWS_WRITE_RAW);
                    if (m < 0) { return -1; }
                    rb_drop(&sess->ws_to_unix, m);
                }
            }
            if (!rb_is_empty(&sess->ws_to_unix)) {
                lws_callback_on_writable(wsi);
            }
            break;
        case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
            log_error("backend socket connect error: %s", in ? (char *)in : "unknown");
            /* fall through */
        case LWS_CALLBACK_RAW_CLOSE:
            if (sess) {
                sess->unix_wsi = NULL;
                if (sess->ws_wsi) {
                    lws_set_timeout(sess->ws_wsi, PENDING_TIMEOUT_CLOSE_SEND, LWS_TO_KILL_ASYNC);
                }
            }
            break;
        default:
            break;
    }
    return 0;
}
static struct lws_protocols protocols[] = {
    {
        .name=WS_PROTO,
        .callback=on_ws,
        .per_session_data_size=sizeof(session_t),
        .rx_buffer_size = 32768,
        .tx_packet_size = 32768,
    },
    {
        .name = WS_SPICE_PROTO, /* Required for spice-html5 */
        .callback = on_ws,
        .per_session_data_size = sizeof(session_t),
        .rx_buffer_size = 32768,
        .tx_packet_size = 32768,
    },
    {
        .name=RAW_PROTO,
        .callback=on_raw,
        .per_session_data_size=0,
        .rx_buffer_size = 32768,
        .tx_packet_size = 32768,
    },
    LWS_PROTOCOL_LIST_TERM
};
#include <signal.h>
static volatile sig_atomic_t interrupted;
static void on_signal(int sig) {
    (void)sig;
    log_error("on_signal %d, quit", sig);
    interrupted = 1;
}
int main(int argc, char **argv) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    if (g_env.token_path[0] == '\0') { usage(argv[0]); exit(1); }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
    //lws_set_log_level(LLL_ERR | LLL_WARN | LLL_NOTICE | LLL_INFO | LLL_HEADER | LLL_CLIENT, NULL);
    struct lws_context_creation_info info = { .iface = g_env.ip_str, .port = g_env.port, .protocols = protocols, .gid = -1, .uid = -1, };
    if (g_env.socket_path[0] != '\0') {
        info.options = LWS_SERVER_OPTION_UNIX_SOCK;
        info.iface = g_env.socket_path;
        info.port = 0;
        log_info("ws listen %s, token path [%s]", g_env.socket_path, g_env.token_path);
    } else {
        log_info("ws listen %s:%d, token path [%s]", g_env.ip_str, g_env.port, g_env.token_path);
    }
    struct lws_context *context = lws_create_context(&info);
    if (!context) return 1;
    while (!interrupted) {
        if (lws_service(context, 0) < 0) { break; }
    }
    lws_context_destroy(context);
    return 0;
}
