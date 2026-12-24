#ifndef __VIRT_DOMAIN_H_145049_2263546733__INC__
#define __VIRT_DOMAIN_H_145049_2263546733__INC__
#ifdef __cplusplus
extern "C" {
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

#define MAX_DISKS       32
#define MAX_NETS        4
#define DESC_LEN        256
#define DISK_DEVICE_LEN 16
#define DISK_TYPE_LEN   16
#define DISK_BUS_LEN    16
#define DISK_DEV_LEN    4
#define DISK_VOL_LEN    256
#define NET_TYPE_LEN    16
#define NET_DEV_LEN     16
#define NET_MODEL_LEN   16
#define NET_MAC_LEN     24
#define DEV_XML_LEN     1024 
struct domain_t {
    char uuid[VIR_UUID_STRING_BUFLEN];
    uint8_t state;
    char desc[DESC_LEN];
    uint32_t curcpu;
    uint32_t maxcpu;
    uint32_t curmem;   /* KiB */
    uint32_t maxmem;   /* KiB */
    uint64_t cputime;  /* Nanoseconds */
    char last_virtio[DISK_DEV_LEN];
    char last_ide[DISK_DEV_LEN];
    char last_sata[DISK_DEV_LEN];
    uint8_t disk_count;
    struct {
        char device[DISK_DEVICE_LEN];
        char type[DISK_TYPE_LEN];
        char bus[DISK_BUS_LEN];
        char dev[DISK_DEV_LEN];
        char vol[DISK_VOL_LEN];
        char xml[DEV_XML_LEN];
    } disks[MAX_DISKS];
    uint8_t net_count;
    struct {
        char type[NET_TYPE_LEN];
        char dev[NET_DEV_LEN];
        char model[NET_MODEL_LEN];
        char mac[NET_MAC_LEN];
        char xml[DEV_XML_LEN];
    } nets[MAX_NETS];
};
EXPORT_API int libvirt_domain(const char *uri, const char *uuid, struct domain_t *out);

#ifdef __cplusplus
}
#endif
#endif
