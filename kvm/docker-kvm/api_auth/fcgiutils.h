#ifndef __FCGIUTILS_H_080027_584474320__INC__
#define __FCGIUTILS_H_080027_584474320__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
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
#include <stdbool.h>
#include <sys/socket.h>
static inline bool is_unix_socket(int sockfd) {
    struct sockaddr_storage addr;
    socklen_t len = sizeof(addr);
    if (getsockname(sockfd, (struct sockaddr *)&addr, &len) == -1) { return false; }
    return (addr.ss_family == AF_UNIX);
}
#include <stdlib.h>
static inline const char *get_env(const char *env, const char *default_val) {
    const char *val = getenv(env);
    if (!val || val[0] == '\0') { return default_val; }
    return val;
}
#ifdef __cplusplus
}
#endif
#endif
