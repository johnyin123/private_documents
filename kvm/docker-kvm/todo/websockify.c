#define G_ENV_DEF
#include "global.h"
#include "websockify.h"
#include <libwebsockets.h>
#include <string.h>
#include <stdlib.h>
#define WS_PROTO        "ws-proxy"
#define RAW_PROTO       "unix-raw"
#define RING_DEPTH      64
typedef struct {
    struct lws *ws_wsi;
    struct lws *unix_wsi;
    struct lws_ring *ws_to_unix_ring;
    struct lws_ring *unix_to_ws_ring;
    uint32_t tail_unix;
    uint32_t tail_ws;
    token_t backend;
} session_t;
struct msg { void *payload; size_t len; };
static void destroy_message(void *msg) {
    struct msg *m = (struct msg *)msg;
    free(m->payload);
    m->payload = NULL;
    m->len = 0;
}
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
            sess->ws_to_unix_ring = lws_ring_create(sizeof(struct msg), RING_DEPTH, destroy_message);
            sess->unix_to_ws_ring = lws_ring_create(sizeof(struct msg), RING_DEPTH, destroy_message);
            // char uri[PATH_MAX];
            // if (lws_hdr_copy(wsi, uri, sizeof(uri), WSI_TOKEN_GET_URI) <= 0) { return -1; }
            char val[512];
            if (lws_get_urlarg_by_name_safe(wsi, "token", val, sizeof(val)) <= 0) { return -1; }
            if (!get_backend(val, &(sess->backend))) { return -1; }
            // Connect to the Unix Domain Socket in RAW mode
            struct lws_client_connect_info ccinfo = {0};
            ccinfo.context = lws_get_context(wsi);
            ccinfo.vhost = lws_get_vhost(wsi);
            if (sess->backend.is_unix) {
                log_debug("Backend UNIX %s", sess->backend.host);
                ccinfo.address = sess->backend.host;
                ccinfo.host = "localhost";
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
            sess->unix_wsi = lws_client_connect_via_info(&ccinfo);
            if (!sess->unix_wsi) {
                log_debug("client_connect_via_info failed");
                return -1;
            }
            break;
        case LWS_CALLBACK_RECEIVE: 
            if (!sess || !sess->unix_wsi) return -1;
            if (lws_ring_get_count_free_elements(sess->ws_to_unix_ring) == 0) {
                lws_rx_flow_control(wsi, 0); // Apply backpressure if Unix socket is slow
                break;
            }
            struct msg amsg;
            amsg.len = len;
            amsg.payload = malloc(LWS_PRE + len);
            memcpy((char *)amsg.payload + LWS_PRE, in, len);
            lws_ring_insert(sess->ws_to_unix_ring, &amsg, 1);
            lws_callback_on_writable(sess->unix_wsi); // Trigger Unix socket write
            break;
        case LWS_CALLBACK_SERVER_WRITEABLE:
            if (!sess) break;
            const struct msg *pmsg = lws_ring_get_element(sess->unix_to_ws_ring, &sess->tail_ws);
            if (!pmsg) break;
            // Forward raw bytes from Unix socket as a binary WebSocket message
            int m = lws_write(wsi, (unsigned char *)pmsg->payload + LWS_PRE, pmsg->len, LWS_WRITE_BINARY);
            if (m < (int)pmsg->len) return -1;
            lws_ring_consume(sess->unix_to_ws_ring, &sess->tail_ws, NULL, 1);
            if (sess->unix_wsi) lws_rx_flow_control(sess->unix_wsi, 1); // Resume reading from Unix sock
            if (lws_ring_get_element(sess->unix_to_ws_ring, &sess->tail_ws))
                lws_callback_on_writable(wsi);
            break;
        case LWS_CALLBACK_CLOSED:
            if (sess) {
                sess->ws_wsi = NULL;
                if (sess->unix_wsi) {
                    lws_set_timeout(sess->unix_wsi, PENDING_TIMEOUT_CLOSE_SEND, LWS_TO_KILL_ASYNC);
                }
                lws_ring_destroy(sess->ws_to_unix_ring);
                lws_ring_destroy(sess->unix_to_ws_ring);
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
        // Ready to send any queued WS messages that arrived during connect
        if (sess && lws_ring_get_element(sess->ws_to_unix_ring, &sess->tail_unix))
            lws_callback_on_writable(wsi);
        break;
    case LWS_CALLBACK_RAW_RX: {
        if (!sess || !sess->ws_wsi) return -1;
        if (lws_ring_get_count_free_elements(sess->unix_to_ws_ring) == 0) {
            lws_rx_flow_control(wsi, 0); // Apply backpressure if WS client is slow
            break;
        }
        struct msg amsg;
        amsg.len = len;
        amsg.payload = malloc(LWS_PRE + len);
        memcpy((char *)amsg.payload + LWS_PRE, in, len);
        lws_ring_insert(sess->unix_to_ws_ring, &amsg, 1);
        lws_callback_on_writable(sess->ws_wsi); // Trigger WebSocket write
        break;
    }
    case LWS_CALLBACK_CLIENT_WRITEABLE:
    case LWS_CALLBACK_RAW_WRITEABLE: {
        if (!sess) break;
        const struct msg *pmsg = lws_ring_get_element(sess->ws_to_unix_ring, &sess->tail_unix);
        if (!pmsg) break;
        // Write raw bytes directly to the Unix socket
        int m = lws_write(wsi, (unsigned char *)pmsg->payload + LWS_PRE, pmsg->len, LWS_WRITE_RAW);
        if (m < (int)pmsg->len) return -1;
        lws_ring_consume(sess->ws_to_unix_ring, &sess->tail_unix, NULL, 1);
        if (sess->ws_wsi) lws_rx_flow_control(sess->ws_wsi, 1); // Resume reading from WS
        if (lws_ring_get_element(sess->ws_to_unix_ring, &sess->tail_unix))
            lws_callback_on_writable(wsi);
        break;
    }
    case LWS_CALLBACK_RAW_CLOSE:
        if (sess) {
            sess->unix_wsi = NULL;
            if (sess->ws_wsi) {
                lws_set_timeout(sess->ws_wsi, PENDING_TIMEOUT_CLOSE_SEND, LWS_TO_KILL_ASYNC);
            } else {
                lws_ring_destroy(sess->ws_to_unix_ring);
                lws_ring_destroy(sess->unix_to_ws_ring);
            }
        }
        break;
    default:
        break;
    }
    return 0;
}
static struct lws_protocols protocols[] = {
    { .name=WS_PROTO, .callback=on_ws,  .per_session_data_size=sizeof(session_t), .rx_buffer_size=4096 },
    { .name=RAW_PROTO,.callback=on_raw, .per_session_data_size=0, .rx_buffer_size=4096 },
    LWS_PROTOCOL_LIST_TERM
};
#include <signal.h>
static volatile sig_atomic_t interrupted;
static void on_signal(int sig) {
    (void)sig;
    interrupted = 1;
}
int main(int argc, char **argv)
{
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    if (g_env.token_path[0] == '\0') { usage(argv[0]); exit(1); }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    lws_set_log_level(LLL_ERR | LLL_WARN | LLL_NOTICE, NULL);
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
