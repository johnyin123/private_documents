#ifndef __JSON_UTILS_H_090537_1938569603__INC__
#define __JSON_UTILS_H_090537_1938569603__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define JSMN_STATIC
#include "jsmn.h"
#include "utils.h"
static inline bool set_STR(const char *js, const jsmntok_t *t, char *dst, size_t max) {
    if (t->type != JSMN_STRING) return false;
    int r = CPY_MEM_STR(dst, max, js + t->start, t->end - t->start);
    return r >= 0 && (size_t)r < max;
}
static inline bool set_INT(const char *js, const jsmntok_t *t, uint16_t *dst) {
    char buf[16], *end;
    if (t->type != JSMN_PRIMITIVE) return false;
    int r = CPY_MEM_STR(buf, sizeof(buf), js + t->start, t->end - t->start);
    if (r < 0 || (size_t)r >= sizeof(buf)) return false;
    unsigned long v = strtoul(buf, &end, 10);
    if (end == buf || *end != '\0' || v > UINT16_MAX) return false;
    *dst = (uint16_t)v;
    return true;
}
static inline bool set_BOOL(const char *js, const jsmntok_t *t, bool *dst) {
    int n = t->end - t->start;
    if (t->type != JSMN_PRIMITIVE) return false;
    if (n == 4 && !strncmp(js + t->start, "true", 4))  return (*dst = true, true);
    if (n == 5 && !strncmp(js + t->start, "false", 5)) return (*dst = false, true);
    return false;
}
static inline int tok_eq(const char *json, const jsmntok_t *tok, const char *s) {
    size_t len = (size_t)(tok->end - tok->start);
    return (tok->type == JSMN_STRING && strlen(s) == len && strncmp(json + tok->start, s, len) == 0);
}
static inline int skip_token(const jsmntok_t *tok, int count, int idx) {
    int n = 1;
    for (int i = 0; i < n && (idx + i) < count; i++) {
        if (tok[idx + i].type == JSMN_OBJECT) n += tok[idx + i].size * 2;
        else if (tok[idx + i].type == JSMN_ARRAY) n += tok[idx + i].size;
    }
    return (idx + n > count) ? count : idx + n;
}
#define CALL_STR(js, v, f)  set_STR(js, v, f, sizeof(f))
#define CALL_INT(js, v, f)  set_INT(js, v, &(f))
#define CALL_BOOL(js, v, f) set_BOOL(js, v, &(f))

typedef struct {
    const char *ptr;
    size_t len;
    jsmntype_t type; // JSMN_STRING, JSMN_PRIMITIVE, JSMN_OBJECT, or JSMN_ARRAY
} json_slice_t;
#define JSON_ARRAY_MAX_LINES      5000
/* 1 + 2N, perline N(col)element, and tokens=(2N+1)*LINES */ 
static inline int query_record(const char *json, size_t json_len, const char *key1, const char *val1, const char *key2, const char *val2, json_slice_t *out_record) {
    if (!json || !key1 || !val1 || !out_record) { return -1; }
    if ((key2 && !val2) || (!key2 && val2)) { return -2; }
    jsmntok_t tokens[JSON_ARRAY_MAX_LINES * 2 * 10];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, json, json_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_ARRAY) { return -3; }
    int array_len = tokens[0].size;
    int idx = 1;
    for (int i = 0; i < array_len && idx < tok_cnt; i++) {
        int obj_idx = idx;
        const jsmntok_t *obj = &tokens[obj_idx];
        if (obj->type != JSMN_OBJECT) {
            idx = skip_token(tokens, tok_cnt, idx);
            continue;
        }
        int matched1 = 0;
        int matched2 = (key2 == NULL); // Already satisfied if second pair is omitted
        int num_pairs = obj->size;
        int pair_idx = obj_idx + 1;
        for (int p = 0; p < num_pairs && (pair_idx + 1) < tok_cnt; p++) {
            const jsmntok_t *key = &tokens[pair_idx];
            const jsmntok_t *val = &tokens[pair_idx + 1];
            if (!matched1 && tok_eq(json, key, key1) && tok_eq(json, val, val1)) {
                matched1 = 1;
            }
            if (!matched2 && tok_eq(json, key, key2) && tok_eq(json, val, val2)) {
                matched2 = 1;
            }
            if (matched1 && matched2) {
                out_record->ptr = json + obj->start;
                out_record->len = (size_t)(obj->end - obj->start);
                out_record->type = obj->type;
                return 0;
            }
            pair_idx = skip_token(tokens, tok_cnt, pair_idx + 1);
        }
        idx = skip_token(tokens, tok_cnt, obj_idx);
    }
    return -4;
}

#ifdef __cplusplus
}
#endif
#endif
/*
struct cfg_t { char ip[16]; uint16_t port; bool ssl; };
#define CFG_JSON_TYPE_MAP(X) \
    X(STR,  ip,   "ip")      \
    X(INT,  port, "port")    \
    X(BOOL, ssl,  "ssl")
bool cfg_decode(const char *js, size_t js_len, struct cfg_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct cfg_t){0};
    jsmntok_t tokens[10];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, js, js_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_OBJECT) { return false; }
    for (int i = 1; i + 1 < tok_cnt; i = skip_token(tokens, tok_cnt, i + 1)) {
        if (tokens[i].type != JSMN_STRING) { return false; }
        bool ok = true;
        if (0) {}
        #define X(kind, name, key) \
            else if (tok_eq(js, &tokens[i], key)) ok = CALL_##kind(js, &tokens[i + 1], ret->name);
        CFG_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
*/
