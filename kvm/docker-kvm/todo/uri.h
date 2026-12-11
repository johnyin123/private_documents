#ifndef __URI_H_140410_2100624581__INC__
#define __URI_H_140410_2100624581__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
#include <stdbool.h>
#include <stddef.h>
bool starts_with(const char *str, const char *prefix);
bool ends_with(const char *str, const char *suffix);
void url_decode(char *s);
#define STR_MAX_LEN 64
#define MAX_DIRS    4
struct req_t {
    char items[MAX_DIRS][STR_MAX_LEN];
    size_t len;
};
#include <fcgiapp.h>
typedef int (*method_func_t)(const char *method, FCGX_Request *req, const struct req_t *path);
int decode_uri(const char *path, struct req_t *output);
typedef bool (*req_comp_func_t)(const struct req_t *req, const struct req_t *suffix);
bool req_startswith(const struct req_t *req, const struct req_t *prefix);
bool req_endswith(const struct req_t *req, const struct req_t *suffix);
bool req_equal(const struct req_t *a, const struct req_t *b);

#ifdef __cplusplus
}
#endif
#endif
