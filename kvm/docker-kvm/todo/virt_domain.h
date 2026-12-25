#ifndef __VIRT_DOMAIN_H_145049_2263546733__INC__
#define __VIRT_DOMAIN_H_145049_2263546733__INC__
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

#define MAX_DISKS       16
#define MAX_NETS        4
#define DISK_DEV_LEN    4
#include "const.h"
#include <stdint.h>
#include <libvirt/libvirt.h>
#include <libxml/parser.h>
typedef struct { const char *ptr; size_t len; } str_view_t;
struct domain_t {
    xmlDocPtr xml_doc;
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
    struct {
        str_view_t vm_ipaddr;
        str_view_t vm_gateway;
        time_t vm_create;
        str_view_t vm_creater;
    } meta;
    struct {
        uint8_t type;
        uint16_t port;                  /* 0 if autoport / unassigned (-1) */
        str_view_t listen;
    } graphics;
    uint8_t disk_count;
    struct {
        uint8_t device;
        uint8_t type;
        uint8_t bus;
        str_view_t dev;
        str_view_t vol;
        str_view_t xml;
    } disks[MAX_DISKS];
    uint8_t net_count;
    struct {
        uint8_t type;
        uint8_t model;
        str_view_t dev;
        str_view_t mac;
        str_view_t xml;
    } nets[MAX_NETS];
};
EXPORT_API int get_domain_info(struct virt_ctx *ctx, struct domain_t *out);
EXPORT_API void free_domain_info(struct domain_t *out);

#ifdef __cplusplus
}
#endif
#endif
