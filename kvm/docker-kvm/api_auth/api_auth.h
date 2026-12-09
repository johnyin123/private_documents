#ifndef __FCGI_JWT_H_083943_66961121__INC__
#define __FCGI_JWT_H_083943_66961121__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <limits.h>
typedef struct {
    char socket_path[PATH_MAX];
    unsigned int expire_sec;
    struct {
        unsigned char pri_key[4096], pub_key[4096];
        int pri_len, pub_len;
    };
    int trace_level;
} g_env_t;
#define MAX_POST_JSON 4096
#define EXPIRE_SEC    3600
#define UNIX_SOCK     "/tmp/api_auth.sock"
#define SOCK_MODE     0600
#define PRI_FILE      "jwt-srv.key"
#define PUB_FILE      "jwt-srv.pem"
#define LDAP_BASE_DN  "ou=people,dc=test,dc=internal"
#define LDAP_UID_FMT  "uid"
#define DEMO_USER     "admin"
#define DEMO_PASS     "simplekvm"
#ifndef XSTR
#define XSTR(s)       STR(s)
#endif
#ifndef STR
#define STR(s)        #s
#endif
#ifndef G_ENV_DEF
    extern g_env_t g_env;
#else
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <getopt.h>
g_env_t g_env = {
    .socket_path = UNIX_SOCK,
    .expire_sec = EXPIRE_SEC,
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="hu:";
struct option opt_long[] = {
    { "sock",    required_argument, NULL, 'u' },
    { "expire",  required_argument, NULL, 257 },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, // values > 255
    { 0, 0, 0, 0 }
};
static inline void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "  env: JWT_PRIKEY=" PRI_FILE ",JWT_PUBKEY=" PUB_FILE "\n"
        "  env: LDAP_SRV_URL=NULL,LDAP_BASE_DN=" LDAP_BASE_DN ",LDAP_UID_FMT=" LDAP_UID_FMT "\n"
        "    -u|--sock     <path>   unix socket, default " UNIX_SOCK "\n" 
        "    --expire      <int>    expire second, default " XSTR(EXPIRE_SEC) "\n" 
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static inline int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 'u': STR_CPY(g_env.socket_path, ARRAY_LEN(g_env.socket_path), optarg); break;
            case 257: g_env.expire_sec = strtoul(optarg, NULL, 10); break;
            case 'h': usage(argv[0]); exit(0);
            case 256: fprintf(stdout, "version\n"); exit(0);
            default: usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
#endif
#include <stdbool.h>
#include <stddef.h>
bool ldap_login(const char *srv_url, const char *base_dn, const char *uid_attr, const char *username, const char *password);
bool parse_login_json(const char *json, char *user, size_t user_sz, char *pass, size_t pass_sz);
bool sign_jwt_rs256(const char *name, unsigned int expire_sec, const unsigned char *pri_key, int pri_len, char *token, size_t len);
bool verify_jwt_rs256(const char *token, const unsigned char *pub_key, int pub_len, char *user, size_t len);

#define HTTP200     "200 OK"
#define HTTP400     "400 Bad Request"
#define HTTP401     "401 Unauthorized"
#define HTTP403     "403 Forbidden"
#define HTTP404     "404 Not Found"
#define HTTP500     "500 Internal Server Error"
#define MSG_HTTP400 "{\"error\":\"Bad Request\"}"
#define MSG_HTTP401 "{\"error\":\"Unauthorized\"}"
#define MSG_HTTP403 "{\"error\":\"Forbidden\"}"
#define MSG_HTTP404 "{\"error\":\"not_found\"}"
#define MSG_HTTP500 "{\"error\":\"Internal Server Error\"}"
#define MSG_AUTH_OK "{\"result\":\"OK\",\"desc\":\"login ok\",\"token\":\"%s\",\"expires\":%d}"
#define SEND_RESPONSE(req, status, fmt, ...) ({ \
    int _ret = -1; \
    int _len = snprintf(NULL, 0, fmt, ##__VA_ARGS__); \
    if (_len >= 0) { \
        FCGX_FPrintF((req)->out, \
            "Status: %s\r\n" \
            "Content-Type: application/json; charset=utf-8\r\n" \
            "Content-Length: %d\r\n\r\n", \
            status, _len); \
        _ret = FCGX_FPrintF((req)->out, fmt, ##__VA_ARGS__); \
    } \
    _ret; \
})

#ifdef __cplusplus
}
#endif
#endif
