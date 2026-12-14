#define G_ENV_DEF
#include "api_auth.h"
#include "utils.h"
#include "fcgiutils.h"
#include <fcgiapp.h>
#include <string.h>
#define N_WORKERS  4
/* --- Helper: Read PEM file into a memory buffer --- */
static int read_file(const char *path, unsigned char *buf, size_t sz) {
    if(!buf || sz<=1) return -1;
    FILE *f = fopen(path, "rb");
    if(!f) { buf[0] = '\0'; return -2; }
    size_t n = fread(buf, 1, sz - 1, f);
    if(ferror(f)) n = 0;
    fclose(f);
    buf[n] = '\0';
    return n;
}
/* --- FastCGI Request Router --- */
#include <sys/stat.h>
#include <unistd.h>
static int fcgx_read_post_json(FCGX_Request *req, char *dst, size_t dst_size) {
    if (!req || !dst || dst_size < 2) { return -1; }
    const char *clen_str = FCGX_GetParam("CONTENT_LENGTH", req->envp);
    if (!clen_str || clen_str[0] == '\0') { return -2; }
    char *endptr = NULL;
    unsigned long content_len = strtoul(clen_str, &endptr, 10);
    if (*endptr != '\0' || content_len == 0 || content_len >= dst_size) { return -3; /* Reject empty or oversized payloads */ }
    int total_read = 0;
    while ((unsigned long)total_read < content_len) {
        int n = FCGX_GetStr(dst + total_read, (int)(content_len - (unsigned long)total_read), req->in);
        if (n <= 0) {
            dst[0] = '\0';
            return -4; /* Client disconnected prematurely */
        }
        total_read += n;
    }
    dst[total_read] = '\0';
    return total_read;
}
static int api_login(FCGX_Request *req, const char *srv_url, const char *base_dn, const char *uid_attr) {
    char buf[MAX_POST_JSON], user[128], pass[128];
    if (fcgx_read_post_json(req, buf, sizeof(buf)) > 0) {
        log_debug("json [%s]", buf);
        if (parse_login_json(buf, user, sizeof(user), pass, sizeof(pass))) {
            log_debug("user [%s], pass [%s]", user, pass);
            if (srv_url) {
                if (!ldap_login(srv_url, base_dn, uid_attr, user, pass)) {
                    return SEND_RESPONSE(req,  HTTP_401, MIME_JSON, MSG_HTTP401);
                }
            } else {
                if (strcmp(user, DEMO_USER) != 0 || strcmp(pass, DEMO_PASS) != 0) {
                    return SEND_RESPONSE(req,  HTTP_401, MIME_JSON, MSG_HTTP401);
                }
                log_error("NO LDAP SET, use demo user[%s:%s]", DEMO_USER, DEMO_PASS);
            }
            log_debug("user [%s], pass [%s] login ok", user, pass);
            if (sign_jwt_rs256(user, g_env.expire_sec, g_env.pri_key, g_env.pri_len, buf, sizeof(buf))) {
                return SEND_RESPONSE(req,  HTTP_200, MIME_JSON, MSG_AUTH_OK, buf, g_env.expire_sec);
            }
        }
    }
    return SEND_RESPONSE(req,  HTTP_400, MIME_JSON, MSG_HTTP400);
}
#include <ctype.h>
static bool get_cookie_value(FCGX_Request* req, const char* key, char* val, size_t val_len) {
    if (!req || !key || !val || val_len == 0) { return false; }
    const char* raw_cookies = FCGX_GetParam("HTTP_COOKIE", req->envp);
    if (!raw_cookies) { return false; }
    size_t key_len = strlen(key);
    const char* p = raw_cookies;
    while (*p != '\0') {
        // Skip leading whitespace and semicolons
        while (*p == ';' || isspace((unsigned char)*p)) { p++; }
        if (*p == '\0') { break; }
        // Check for exact "key=" match
        if (strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
            const char* start = p + key_len + 1;
            const char* end = strchr(start, ';');
            size_t len = end ? (size_t)(end - start) : strlen(start);
            // Trim trailing whitespace
            while (len > 0 && isspace((unsigned char)start[len - 1])) { len--; }
            // Ensure value + null terminator fits in caller's buffer
            if (len >= val_len) { return false; }
            CPY_MEM_STR(val, val_len, start, len);
            return true;
        }
        // Jump to next cookie pair
        const char* next = strchr(p, ';');
        if (!next) { break; }
        p = next + 1;
    }
    return false;
}
static int api_refresh(FCGX_Request *req, const char *srv_url, const char *base_dn, const char *uid_attr) {
    char buf[MAX_POST_JSON], user[128];
    const char *auth_hdr = FCGX_GetParam("HTTP_AUTHORIZATION", req->envp);
    if (!auth_hdr || strncmp(auth_hdr, "Bearer ", 7) != 0) {
        if (!get_cookie_value(req, "token", buf, sizeof(buf))) {
            log_error("refresh no found auth header");
            return SEND_RESPONSE(req,  HTTP_401, MIME_JSON, MSG_HTTP401);
        }
    } else {
        STR_CPY(buf, sizeof(buf), auth_hdr + 7);
    }
    if (!verify_jwt_rs256(buf, g_env.pub_key, g_env.pub_len, user, sizeof(user))) {
        return SEND_RESPONSE(req,  HTTP_401, MIME_JSON, MSG_HTTP401);
    }
    if (sign_jwt_rs256(user, g_env.expire_sec, g_env.pri_key, g_env.pri_len, buf, sizeof(buf))) {
        return SEND_RESPONSE(req,  HTTP_200, MIME_JSON, MSG_AUTH_OK, buf, g_env.expire_sec);
    }
    return SEND_RESPONSE(req,  HTTP_400, MIME_JSON, MSG_HTTP400);
}
struct thread_arg_t {
    int sock;
    const char* ldap_base_dn;
    const char* ldap_uid_fmt;
    const char* ldap_srv_url;
};
static void *worker_thread(void *arg) {
    struct thread_arg_t *t_args = arg;
    for (;;) {
        FCGX_Request req;
        if ((FCGX_InitRequest(&req, t_args->sock, 0)!=0) || (FCGX_Accept_r(&req)!=0)) {
            FCGX_Finish_r(&req);
            continue;
        }
        const char *uri = FCGX_GetParam("DOCUMENT_URI", req.envp);
        const char *method = FCGX_GetParam("REQUEST_METHOD", req.envp);
        if (uri && strcmp(uri, "/api/login") == 0 && method && strcmp(method, "POST") == 0) {
            api_login(&req, t_args->ldap_srv_url, t_args->ldap_base_dn, t_args->ldap_uid_fmt);
        } else if (uri && strcmp(uri, "/api/refresh") == 0 && method && strcmp(method, "GET") == 0) {
            api_refresh(&req, t_args->ldap_srv_url, t_args->ldap_base_dn, t_args->ldap_uid_fmt);
        } else {
            SEND_RESPONSE(&req,  HTTP_404, MIME_JSON, MSG_HTTP404);
        }
        FCGX_Finish_r(&req);
    }
    log_info("worker exit");
    return NULL;
}
#include <pthread.h>
#include <signal.h>
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    signal(SIGPIPE, SIG_IGN); /* Ignore SIGPIPE client disconnects don't crash */
    struct thread_arg_t t_args = { .sock = -1, };
    t_args.ldap_base_dn = get_env("LDAP_BASE_DN", LDAP_BASE_DN);
    t_args.ldap_uid_fmt = get_env("LDAP_UID_FMT", LDAP_UID_FMT);
    t_args.ldap_srv_url = get_env("LDAP_SRV_URL", NULL);
    const char* pri_file = get_env("JWT_PRIKEY", PRI_FILE);
    const char* pub_file = get_env("JWT_PUBKEY", PUB_FILE);
    log_info("listen [%s], LDAP[%s], BASE_DN[%s], UID=[%s], PRI[%s], PUB[%s]", g_env.socket_path, t_args.ldap_srv_url, t_args.ldap_base_dn, t_args.ldap_uid_fmt, pri_file, pub_file);
    if ((g_env.pri_len = read_file(pri_file, g_env.pri_key, sizeof(g_env.pri_key))) <= 0) {
        log_error("pri key [%s] read failed", pri_file);
        return 1;
    }
    if ((g_env.pub_len = read_file(pub_file, g_env.pub_key, sizeof(g_env.pub_key))) <= 0) {
        log_error("pub key [%s] read failed", pub_file);
        return 2;
    }
    if (FCGX_Init()!=0 || (t_args.sock = FCGX_OpenSocket(g_env.socket_path, 128))<0) {
        log_error("FCGX_Init failed");
        return 3;
    }
    if (is_unix_socket(t_args.sock)) { chmod(g_env.socket_path, SOCK_MODE); }
    pthread_t workers[N_WORKERS];
    for (int i=0; i<N_WORKERS; i++) {
        pthread_create(&workers[i], NULL, worker_thread, &t_args);
    }
    for (int i=0; i<N_WORKERS; i++) {
        pthread_join(workers[i], NULL);
    }
    close(t_args.sock);
    return 0;
}
/*
upstream real_api_auth {
    server unix:/tmp/api_auth.sock;
    keepalive 16;
}
server {
    listen 19999;
    server_name _;
    location = /api/login {
        proxy_cache off;
        # rewrite ^/.*$ /api/login break;
        if ($request_method !~ ^(POST)$) { return 405; }
        include /etc/nginx/fastcgi_params;
        fastcgi_pass real_api_auth;
    }
    location = /api/refresh {
        proxy_cache off;
        # fastcgi_keep_conn on;
        if ($request_method !~ ^(GET)$) { return 405; }
        include /etc/nginx/fastcgi_params;
        fastcgi_pass real_api_auth;
    }
    location / { keepalive_timeout 0; return 444; }
}
*/
