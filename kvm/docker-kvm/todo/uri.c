#include "uri.h"
#include "utils.h"
#include <string.h>
bool starts_with(const char *str, const char *prefix) {
    return strncmp(str, prefix, strlen(prefix)) == 0;
}
bool ends_with(const char *str, const char *suffix) {
    if (!str || !suffix) return false;
    size_t lenstr = strlen(str);
    size_t lensuffix = strlen(suffix);
    if (lensuffix > lenstr) return false;
    // Use GCC __builtin_memcmp for optimization potential
    return __builtin_memcmp(str + lenstr - lensuffix, suffix, lensuffix) == 0;
}
#include <ctype.h>
static inline int hex(char c) {
    if ('0'<=c && c<='9') return c-'0';
    if ('a'<=c && c<='f') return c-'a'+10;
    if ('A'<=c && c<='F') return c-'A'+10;
    return -1;
}
void url_decode(char *s) {
    char *dst = s;
    while(*s) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            int hi = hex(s[1]);
            int lo = hex(s[2]);
            *dst++ = (char)((hi << 4) | lo);
            s += 3;
        } else if (*s == '+') {
            *dst++ = ' ';
            s++;
        } else {
            *dst++ = *s++;
        }
    }
    *dst = '\0';
}
#include <regex.h>
int decode_uri(const char *path, struct req_t *output) {
    if (!path || path[0] != '/' || !output) { return -1; }
    const char *pattern = "/([^/]+)";
    regex_t regex;
    regmatch_t pmatch[2]; // [0] = "/dir", [1] = "dir"
    if (regcomp(&regex, pattern, REG_EXTENDED) != 0) { return -2; }
    const char *cursor = path;
    *output = (struct req_t){0};
    while (regexec(&regex, cursor, 2, pmatch, 0) == 0) {
        if (output->len >= MAX_DIRS) { regfree(&regex); return -3; }
        size_t start = (size_t)pmatch[1].rm_so;
        size_t item_len = (size_t)pmatch[1].rm_eo - start;
        if (item_len >= STR_MAX_LEN) { regfree(&regex); return -4; }
        CPY_MEM_STR(output->items[output->len], STR_MAX_LEN, cursor + start, item_len);
        output->len++;
        cursor += pmatch[0].rm_eo;
    }
    regfree(&regex);
    return 0;
}
bool req_equal(const struct req_t *a, const struct req_t *b) {
    if (!a || !b) return false;
    if (a == b) return true;
    if (a->len != b->len || a->len > MAX_DIRS) return false;
    for (size_t i = 0; i < a->len; i++) {
        if (strncmp(a->items[i], b->items[i], STR_MAX_LEN) != 0) { return false; }
    }
    return true;
}
bool req_startswith(const struct req_t *req, const struct req_t *prefix) {
    if (!req || !prefix) { return false; }
    if (prefix->len > req->len || req->len > MAX_DIRS) { return false; }
    for (size_t i = 0; i < prefix->len; i++) {
        if (strncmp(req->items[i], prefix->items[i], STR_MAX_LEN) != 0) { return false; }
    }
    return true;
}
bool req_endswith(const struct req_t *req, const struct req_t *suffix) {
    if (!req || !suffix) { return false; }
    if (suffix->len > req->len || req->len > MAX_DIRS) { return false; }
    size_t offset = req->len - suffix->len;
    for (size_t i = 0; i < suffix->len; i++) {
        if (strncmp(req->items[offset + i], suffix->items[i], STR_MAX_LEN) != 0) { return false; }
    }
    return true;
}
/*
int cidata_iso(const char *method, FCGX_Request *req, const struct req_t *path) {
    UNUSED(path);
    return SEND_RESPONSE(req, HTTP200, "M=%s, U=%s", method, FCGX_GetParam("DOCUMENT_URI", req->envp));
}
int meta_data(const char *method, FCGX_Request *req, const struct req_t *path) {
}
int user_data(const char *method, FCGX_Request *req, const struct req_t *path) {
}
struct {
    struct req_t map;
    method_func_t func;
    req_comp_func_t cmp;
} maps[] = {
    { .map = { .items = { "cidata.iso" }, .len = 1, }, .func=cidata_iso, .cmp = req_endswith, },
    { .map = { .items = { "meta-data" }, .len = 1, }, .func=meta_data, .cmp = req_endswith, },
    { .map = { .items = { "user-data" }, .len = 1, }, .func=user_data, .cmp = req_endswith, },
};
static int map_nofound(const char *method, FCGX_Request *req, const struct req_t *path) {
    log_info("M=%s, U=%s", method, FCGX_GetParam("DOCUMENT_URI", req->envp));
    for (size_t i=0;i<path->len;i++) {
        log_info("%d:[%s]", (int)(i+1), path->items[i]);
    }
    return SEND_RESPONSE(req, HTTP404, MSG_HTTP404);
}
method_func_t getmap(struct req_t *path) {
    for (size_t i=0;i<ARRAY_LEN(maps);i++) {
        if (maps[i].cmp(path, &maps[i].map)) { return maps[i].func; }
    }
    return map_nofound;
}
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    int sock = -1;
    if (FCGX_Init()!=0 || (sock = FCGX_OpenSocket(g_env.socket_path, 128))<0) {
        log_error("FCGX_Init failed");
        return 3;
    }
    if (is_unix_socket(sock)) { chmod(g_env.socket_path, SOCK_MODE); }
    FCGX_Request req;
    struct req_t pathinfo;
    if (FCGX_InitRequest(&req, sock, 0) != 0) {
        log_error("FCGX_InitRequest failed");
        return 4;
    }
    while (FCGX_Accept_r(&req) == 0) {
        const char *uri = FCGX_GetParam("DOCUMENT_URI", req.envp);
        const char *method = FCGX_GetParam("REQUEST_METHOD", req.envp);
        if ( decode_uri(uri, &pathinfo) < 0) {
            SEND_RESPONSE(&req, HTTP404, MSG_HTTP404);
        } else {
            method_func_t func = getmap(&pathinfo);
            func(method, &req, &pathinfo);
        }
        FCGX_FFlush(req.out);
        FCGX_Finish_r(&req);
    }
    return 0;
}
*/
