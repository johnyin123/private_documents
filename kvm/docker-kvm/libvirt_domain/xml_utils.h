#ifndef __XML_UTILS_H_130156_1242473174__INC__
#define __XML_UTILS_H_130156_1242473174__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <stdio.h>
#include <stdarg.h>
#include "virt_oper.h"
#include <libxml/tree.h>
#include <libxml/xpath.h>
#include <libxml/xmlsave.h>
static inline str_view_t dump_node_xml(xmlNodePtr node) {
    str_view_t view = { NULL, 0 };
    if (!node) { return view; }
    xmlBufferPtr buf = xmlBufferCreate();
    if (!buf) { return view; }
    int len = xmlNodeDump(buf, node->doc, node, 0, 0);
    if (len > 0) {
        view.len = (size_t)len;
        /* Detaches the internal buffer without freeing the string; caller frees via xmlFree((void *)view.ptr) */
        view.ptr = (const char *)xmlBufferDetach(buf);
    }
    xmlBufferFree(buf);
    return view;
}
static inline str_view_t xpath_get_view(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr) {
    str_view_t view = { NULL, 0 };
    ctx->node = base;
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval && obj->nodesetval->nodeNr > 0) {
        xmlNodePtr node = obj->nodesetval->nodeTab[0];
        if (node->children && node->children->content) {
            view.ptr = (const char *)node->children->content;
            view.len = strlen(view.ptr);
        }
    }
    if (obj) xmlXPathFreeObject(obj);
    ctx->node = NULL;
    return view;
}
static inline uint64_t xpath_get_u64(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr, uint64_t fallback) {
    str_view_t v = xpath_get_view(ctx, base, expr);
    if (!v.ptr || v.len == 0) { return fallback; }
    char *end = NULL;
    uint64_t val = strtoull(v.ptr, &end, 10);
    return (end == v.ptr + v.len) ? val : fallback;
}
static inline time_t xpath_get_time(xmlXPathContextPtr ctx, const char *expr, time_t fallback) {
    str_view_t v = xpath_get_view(ctx, NULL, expr);
    if (!v.ptr || v.len == 0) { return fallback; }
    struct tm tm = {0};
    char *end = strptime(v.ptr, "%Y-%m-%d %H:%M:%S", &tm);
    if (!end || end != v.ptr + v.len) { return fallback; }
    tm.tm_isdst = -1; /* Use timegm(&tm) instead of mktime(&tm) if timestamp is UTC */
    time_t ts = mktime(&tm);
    return (ts != (time_t)-1) ? ts : fallback;
}
static inline void xpath_set_content(xmlXPathContextPtr ctx, const char *expr, const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof(buf)) { return; }
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval) {
        for (int i = 0; i < obj->nodesetval->nodeNr; i++) {
            xmlNodeSetContent(obj->nodesetval->nodeTab[i], BAD_CAST buf);
        }
    }
    if (obj) xmlXPathFreeObject(obj);
}
#ifdef __cplusplus
}
#endif
#endif
