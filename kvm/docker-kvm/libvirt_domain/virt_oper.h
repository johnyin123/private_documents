#ifndef __VIRT_OPER_H_081158_65995126__INC__
#define __VIRT_OPER_H_081158_65995126__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#if defined(_WIN32) || defined(__WIN32__) || defined(__CYGWIN__)
    #define LIB_INIT
    #define LIB_DEINIT
    #ifdef BUILDING_LIBRARY
        #define EXPORT_API __declspec(dllexport)
    #else
        #define EXPORT_API __declspec(dllimport)
    #endif
#elif defined __GNUC__
    #ifdef BUILDING_LIBRARY
        #define EXPORT_API __attribute__((visibility("default")))
        #define LIB_INIT   __attribute__((constructor))
        #define LIB_DEINIT __attribute__((destructor))
    #else
        #define EXPORT_API extern
        #define LIB_INIT
        #define LIB_DEINIT
    #endif
#else
    #error "Unknown compiler or operating system"
#endif

#include <stdint.h>
#include <stdbool.h>

#ifndef XSTR
#define XSTR(s)       STR(s)
#endif
#ifndef STR
#define STR(s)        #s
#endif
#ifndef VIR_UUID_STRING_BUFLEN
#define VIR_UUID_STRING_BUFLEN (36+1)
#endif
#ifndef LAST_ERROR_BUF_SIZE
#define LAST_ERROR_BUF_SIZE    512
#endif
#define MAX_SNAPSHOT  16
#define MAX_DISKS     16
#define MAX_NETS      4
#define DISK_DEV_LEN  4
#include "const.h"
#include <time.h>
typedef struct { const char *ptr; size_t len; } str_view_t;
struct virt_ctx {
    void *conn;
    void *domain;
    void *xml_doc;
    int snapshot_count;
    char *snapshot_names[MAX_SNAPSHOT];
};
#ifndef HOST_NAME_MAX
#define HOST_NAME_MAX       64
#endif
struct nodeinfo_t { /* struct _virNodeInfo */
    char model[32];
    unsigned long memory;
    unsigned int cpus;
    unsigned int mhz;
    unsigned int nodes;
    unsigned int sockets;
    unsigned int cores;
    unsigned int threads;
    char hostname[HOST_NAME_MAX];
    int active;
    int totalvm;
    uint32_t freemem; /*MiB*/
};
struct meta_t {
    str_view_t vm_ipaddr;
    str_view_t vm_gateway;
    time_t vm_create;
    str_view_t vm_creater;
};
struct disk_t {
    uint8_t device;
    uint8_t type;
    uint8_t bus;
    uint8_t fmt;
    uint32_t capacity_mb;
    uint32_t allocation_mb;
    uint32_t physical_mb;
    str_view_t dev;
    str_view_t vol;
    str_view_t xml;
};
struct net_t {
    uint8_t type;
    uint8_t model;
    str_view_t dev;
    str_view_t mac;
    str_view_t xml;
};
struct graphic_t {
    uint8_t type;
    uint16_t port;                  /* 0 if autoport / unassigned (-1) */
    str_view_t listen;
    str_view_t passwd;
};
struct domain_t {
    str_view_t uuid;
    str_view_t desc;
    uint8_t state;
    uint16_t curcpu;
    uint16_t maxcpu;
    uint32_t curmem;   /* KiB */
    uint32_t maxmem;   /* KiB */
    char last_virtio[DISK_DEV_LEN];
    char last_ide[DISK_DEV_LEN];
    char last_sata[DISK_DEV_LEN];
    struct meta_t meta;
    struct graphic_t graphics;
    uint8_t disk_count;
    struct disk_t disks[MAX_DISKS];
    uint8_t net_count;
    struct net_t nets[MAX_NETS];
};
#ifndef VIR_UUID_STRING_BUFLEN
#define VIR_UUID_STRING_BUFLEN (36+1)
#endif
struct uuid_list_t {
    char uuid[VIR_UUID_STRING_BUFLEN]; /* 37 bytes */
};
EXPORT_API bool init_virt();
EXPORT_API bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid);
EXPORT_API bool virt_node_info(struct virt_ctx *ctx, struct nodeinfo_t *info);
EXPORT_API void virt_ctx_cleanup(struct virt_ctx *ctx);
EXPORT_API bool virt_domxml(struct virt_ctx *ctx, char *xml, size_t len);
EXPORT_API bool virt_start(struct virt_ctx *ctx);
EXPORT_API bool virt_stop(struct virt_ctx *ctx);
EXPORT_API bool virt_poweroff(struct virt_ctx *ctx);
EXPORT_API bool virt_reset(struct virt_ctx *ctx);
EXPORT_API bool virt_define(struct virt_ctx *ctx, const char *xml);
EXPORT_API bool virt_destroy(struct virt_ctx *ctx);
EXPORT_API bool virt_attach(struct virt_ctx *ctx, const char *xml);
EXPORT_API bool virt_detach(struct virt_ctx *ctx, const char *xml);
EXPORT_API bool virt_clone(struct virt_ctx *ctx, const char *new_uuid);
EXPORT_API bool virt_migrate(struct virt_ctx *src_ctx, struct virt_ctx *dst_ctx);
EXPORT_API bool virt_vol_del(struct virt_ctx *ctx, const char *path);
EXPORT_API bool get_domain_info(struct virt_ctx *ctx, struct domain_t *out, const char *uuid);
EXPORT_API const char *virt_strerror();
EXPORT_API void refresh_all_pool(struct virt_ctx *ctx);
EXPORT_API bool virt_setcpu(struct virt_ctx *ctx, unsigned int vcpus);
EXPORT_API bool virt_setmem(struct virt_ctx *ctx, unsigned int mem_mb);
EXPORT_API bool virt_setdesc(struct virt_ctx *ctx, const char *desc);
EXPORT_API bool virt_setmeta(struct virt_ctx *ctx, const char *xml);
EXPORT_API bool virt_snapshot_add(struct virt_ctx *ctx, const char *xml);
EXPORT_API bool virt_snapshot_del(struct virt_ctx *ctx, const char *name);
EXPORT_API bool virt_snapshot_revert(struct virt_ctx *ctx, const char *name);
EXPORT_API bool virt_snapshot_list(struct virt_ctx *ctx, const char ***out_names, int *count);
EXPORT_API bool virt_snapshot_curr(struct virt_ctx *ctx, char *out_name, size_t len);
EXPORT_API bool guest_is_running(struct virt_ctx *ctx);
EXPORT_API int list_all_domains(struct virt_ctx *ctx, struct uuid_list_t *out, size_t out_len);
#ifdef BUILDING_LIBRARY
void set_lasterror(const char *fmt, ...);
#define SET_VIR_ERROR(fmt,...) do { set_lasterror(fmt ":%s", ##__VA_ARGS__, virGetLastErrorMessage()); } while (0)
#define SET_XML_ERROR(fmt,...) do { const xmlError *err = xmlGetLastError(); if (err != NULL) { set_lasterror(fmt " parse failed: (code %d) line %d, col %d[%s]", ##__VA_ARGS__, err->code, err->line, err->int2, err->message); } else { set_lasterror(fmt " parse failed[unknow(possibly out of memory)]", ##__VA_ARGS__); } } while (0)
#endif
#ifdef __cplusplus
}
#endif
#endif
