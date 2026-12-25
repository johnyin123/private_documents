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
#define DESC_LEN        256
#define DISK_DEV_LEN    4
#define DISK_VOL_LEN    256
#define NET_DEV_LEN     16
#define NET_MAC_LEN     24
#define DEV_XML_LEN     512
#define VM_IPADDR_LEN   20
#define VM_GATEWAY_LEN  16
#define VM_CREATER_LEN  16
#define GFX_LISTEN_LEN  16
#include "const.h"
#include <stdint.h>
#include <libvirt/libvirt.h>
struct domain_t {
    char uuid[VIR_UUID_STRING_BUFLEN];
    char desc[DESC_LEN];
    uint8_t state;
    uint16_t curcpu;
    uint16_t maxcpu;
    uint32_t curmem;   /* KiB */
    uint32_t maxmem;   /* KiB */
    char last_virtio[DISK_DEV_LEN];
    char last_ide[DISK_DEV_LEN];
    char last_sata[DISK_DEV_LEN];
    struct {
        char vm_ipaddr[VM_IPADDR_LEN];
        char vm_gateway[VM_GATEWAY_LEN];
        time_t vm_create;
        char vm_creater[VM_CREATER_LEN];
    } meta;
    struct {
        uint8_t type;
        uint16_t port;                  /* 0 if autoport / unassigned (-1) */
        char listen[GFX_LISTEN_LEN];
    } graphics;
    uint8_t disk_count;
    struct {
        uint8_t device;
        uint8_t type;
        uint8_t bus;
        char dev[DISK_DEV_LEN];
        char vol[DISK_VOL_LEN];
        char xml[DEV_XML_LEN];
    } disks[MAX_DISKS];
    uint8_t net_count;
    struct {
        uint8_t type;
        uint8_t model;
        char dev[NET_DEV_LEN];
        char mac[NET_MAC_LEN];
        char xml[DEV_XML_LEN];
    } nets[MAX_NETS];
};
EXPORT_API int get_domain_info(struct virt_ctx *ctx, struct domain_t *out);

#ifdef __cplusplus
}
#endif
#endif
