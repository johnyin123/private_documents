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

#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <stdbool.h>
struct virt_ctx {
    virConnectPtr virt_conn;
    virDomainPtr domain;
    char uuid[VIR_UUID_STRING_BUFLEN];
};
EXPORT_API bool init_virt();
EXPORT_API bool guest_is_running(struct virt_ctx *ctx);
EXPORT_API void virt_ctx_cleanup(struct virt_ctx *ctx);
EXPORT_API bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid);
EXPORT_API bool virt_attach(struct virt_ctx *ctx, const char *xml);
EXPORT_API void refresh_all_pool(struct virt_ctx *ctx);

#ifdef __cplusplus
}
#endif
#endif
