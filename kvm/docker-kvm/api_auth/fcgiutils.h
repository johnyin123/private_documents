#ifndef __FCGIUTILS_H_080027_584474320__INC__
#define __FCGIUTILS_H_080027_584474320__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
#include <stddef.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <fcgiapp.h>
static inline const void *code2ptr(const uint16_t code, const void *tbl[], const size_t tbl_len, const void *nodef) {
    if(code < tbl_len) { return tbl[code] ? tbl[code] : nodef; }
    return nodef;
}
static inline uint16_t str2code(const char *m, size_t len, const void *tbl[], const size_t tbl_len, uint16_t nodef) {
    for(size_t i = 0; i < tbl_len; i++) {
        const char *s = (const char *)tbl[i];
        if(s && strlen(s)==len && memcmp(m, s, len)==0) return (uint16_t)i;
    }
    return nodef;
}
#define S_METHOD(X) \
    X(METHOD_NONE,     NONE) \
    X(METHOD_GET,      GET) \
    X(METHOD_POST,     POST) \
    X(METHOD_PUT,      PUT) \
    X(METHOD_DELETE,   DELETE) \
    X(METHOD_HEAD,     HEAD) \
    X(METHOD_OPTIONS,  OPTIONS) \
    X(METHOD_PATCH,    PATCH) \
    X(METHOD_TRACE,    TRACE) \
    X(METHOD_CONNECT,  CONNECT)
extern const size_t method_map_len;
extern const char *method_map[];
#define METHOD_STR(c) (const char *)code2ptr((c), (const void **)method_map, method_map_len, "NONE")
#define METHOD_CODE(s, len)  str2code((s), (len), (const void **)method_map, method_map_len, METHOD_NONE)
#define _ITEM(c, n)   c,
enum method_t     { S_METHOD(_ITEM) };
#undef _ITEM

#define S_MIME_TYPE(X) \
    X(MIME_BIN,       application/octet-stream) \
    X(MIME_JSON,      application/json) \
    X(MIME_TEXT,      text/plain; charset=utf-8)
extern const char *mime_map[];
extern const size_t mime_map_len;
#define MIME_STR(c)   (const char *)code2ptr((c), (const void **)mime_map, mime_map_len, "application/octet-stream")
#define _ITEM(c, n)   c,
enum mime_t       { S_MIME_TYPE(_ITEM) };
#undef _ITEM

#define S_HTTP_CODE(X) \
    X(100,      Continue) \
    X(200,      OK) \
    X(400,      Bad Request) \
    X(401,      Unauthorized) \
    X(403,      Forbidden) \
    X(404,      Not Found) \
    X(405,      Method Not Allowed) \
    X(406,      Not Acceptable) \
    X(413,      Request Entity Too Large) \
    X(414,      Request-URI Too Long) \
    X(500,      Internal Server Error) \
    X(501,      Not Implemented) \
    X(503,      Service Unavailable) \
    X(505,      HTTP Version not supported)
extern const char *http_code_map[];
extern const size_t http_code_map_len;
#define HTTP_CODE_STR(c) (const char *)code2ptr((c), (const void **)http_code_map, http_code_map_len, "No Defined")
#define _ITEM(c, n)   HTTP_##c = c,
enum http_code_t  { S_HTTP_CODE(_ITEM) };
#undef _ITEM

#define SEND_RESPONSE(req, code, mime, fmt, ...) ({ \
    int _ret = -1; \
    int _len = snprintf(NULL, 0, fmt, ##__VA_ARGS__); \
    if (_len >= 0) { \
        FCGX_FPrintF((req)->out, \
            "Status: %d %s\r\n" \
            "Content-Type: %s\r\n" \
            "Content-Length: %d\r\n\r\n", \
            code, HTTP_CODE_STR(code), \
            MIME_STR(mime), \
            _len); \
        _ret = FCGX_FPrintF((req)->out, fmt, ##__VA_ARGS__); \
    } \
    _ret; \
})

static inline bool starts_with(const char *str, const char *prefix) {
    return strncmp(str, prefix, strlen(prefix)) == 0;
}
static inline bool ends_with(const char *str, const char *suffix) {
    if (!str || !suffix) return false;
    size_t lenstr = strlen(str);
    size_t lensuffix = strlen(suffix);
    if (lensuffix > lenstr) return false;
    // Use GCC __builtin_memcmp for optimization potential
    return __builtin_memcmp(str + lenstr - lensuffix, suffix, lensuffix) == 0;
}
static inline const char* req_get_header(FCGX_Request *r, const char *key) {
    return FCGX_GetParam(key, r->envp);
}
static inline const char* req_method(FCGX_Request *r) {
    return req_get_header(r, "REQUEST_METHOD");
}
static inline const char* req_uri(FCGX_Request *r) {
    return req_get_header(r, "DOCUMENT_URI");
}
static inline const char* req_query(FCGX_Request *r) {
    return req_get_header(r, "QUERY_STRING");
}
static inline const char* req_cookie(FCGX_Request *r) {
    return req_get_header(r, "HTTP_COOKIE");
}
static inline unsigned long req_content_length(FCGX_Request *r) {
    const char *len_str = req_get_header(r, "CONTENT_LENGTH");
    return len_str ? strtol(len_str, NULL, 10) : 0;
}
static inline int req_body(FCGX_Request *req, char *dst, size_t dst_size) {
    unsigned long content_len = req_content_length(req);
    if (content_len == 0 || content_len >= dst_size) { return -3; /* Reject empty or oversized payloads */ }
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
static inline bool query_get(const char *qs, const char *key, char *out, size_t out_sz) {
    if (!qs || !key || !out || out_sz == 0) return false;
    size_t key_len = strlen(key);
    const char *p = qs;
    while (*p) {
        if (strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
            const char *val = p + key_len + 1;
            size_t i = 0;
            while (val[i] && val[i] != '&' && i < out_sz - 1) {
                out[i] = val[i];
                i++;
            }
            out[i] = '\0';
            return true;
        }
        while (*p && *p != '&') p++;
        if (*p == '&') p++;
    }
    return false;
}
#include <stdbool.h>
#include <sys/socket.h>
static inline bool is_unix_socket(int sockfd) {
    struct sockaddr_storage addr;
    socklen_t len = sizeof(addr);
    if (getsockname(sockfd, (struct sockaddr *)&addr, &len) == -1) { return false; }
    return (addr.ss_family == AF_UNIX);
}
static inline const char *get_env(const char *env, const char *default_val) {
    const char *val = getenv(env);
    if (!val || val[0] == '\0') { return default_val; }
    return val;
}
#ifdef __cplusplus
}
#endif
#endif
