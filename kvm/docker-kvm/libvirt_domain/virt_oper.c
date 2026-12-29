#include "virt_oper.h"
#include "utils.h"
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <libxml/parser.h>
#include <string.h>
#ifdef BUILDING_LIBRARY
#include <stdlib.h>
int log_level = LOG_ERR;
const int *trace_level = &log_level;
LIB_INIT static void Initializer() {
    const char* env_val = getenv("TRACE");
    if(env_val) log_level = atoi(env_val);
    log_debug("Library initialized!\n");
}
LIB_DEINIT static void Deinitializer() {
    log_debug("Library deinitialized!\n");
}
#endif
static void virt_error_cb(void *userdata, virErrorPtr err) {
    (void)userdata;
    if (!err || err->level == VIR_ERR_NONE) { return; }
    log_error("****libvirt [%d/%d]: %s", err->domain, err->code, err->message ? err->message : "unknown error");
}
EXPORT_API bool init_virt() {
    if (virInitialize() < 0) { log_error("libvirt init failed"); return false; }
    virSetErrorFunc(NULL, virt_error_cb);
    if (virEventRegisterDefaultImpl() < 0) { SET_VIR_ERROR("libvirt register evloop"); return false; }
    return true;
}
static _Thread_local char last_error_buf[LAST_ERROR_BUF_SIZE] = {0};
EXPORT_API const char *virt_strerror() { return last_error_buf; }
#include <stdarg.h>
#include <stdio.h>
void set_lasterror(const char *fmt, ...) {
    if (fmt == NULL) { last_error_buf[0] = '\0'; return; }
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(last_error_buf, sizeof(last_error_buf), fmt, args);
    va_end(args);
    if (written < 0) { snprintf(last_error_buf, sizeof(last_error_buf), "error formatting message"); }
}
EXPORT_API bool guest_is_running(struct virt_ctx *ctx) {
    if (!ctx || !ctx->domain ) return false;
    int state = 0, reason = 0;
    if (virDomainGetState((virDomainPtr)ctx->domain, &state, &reason, 0) < 0) { return false; }
    return state == VIR_DOMAIN_RUNNING || state == VIR_DOMAIN_PAUSED;
}
EXPORT_API void virt_ctx_cleanup(struct virt_ctx *ctx) {
    if (ctx->xml_doc) { xmlFreeDoc((xmlDocPtr)ctx->xml_doc); }
    if (ctx->domain) { virDomainFree((virDomainPtr)ctx->domain); }
    if (ctx->virt_conn) { virConnectClose((virConnectPtr)ctx->virt_conn); }
}
EXPORT_API bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid) {
    if (!uri || !ctx) { return false; }
    *ctx = (struct virt_ctx){0};
    if ((ctx->virt_conn = virConnectOpen(uri)) == NULL) { return false; }
    if (uuid) {
        STR_CPY(ctx->uuid, sizeof(ctx->uuid), uuid);
        if ((ctx->domain = virDomainLookupByUUIDString((virConnectPtr)ctx->virt_conn, uuid)) == NULL) {
            SET_VIR_ERROR("virt_ctx_init %s", uuid);
            return false;
        }
    }
    return true;
}
EXPORT_API bool virt_attach(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !ctx->domain || !xml) return false;
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainAttachDeviceFlags((virDomainPtr)ctx->domain, xml, flags) < 0) {
        SET_VIR_ERROR("virt_attach %s", xml);
        return false;
    }
    return true;
}
#include <stdlib.h>
EXPORT_API void refresh_all_pool(struct virt_ctx *ctx) {
    if (!ctx || !ctx->virt_conn) return;
    virStoragePoolPtr *pools = NULL;
    int num_pools = virConnectListAllStoragePools((virConnectPtr)ctx->virt_conn, &pools, 0);
    if (num_pools < 0) { log_error("list storage pools: %s", virGetLastErrorMessage()); return; }
    for (int i = 0; i < num_pools; i++) {
        virStoragePoolPtr pool = pools[i];
        const char *name = virStoragePoolGetName(pool);
        int active = virStoragePoolIsActive(pool);
        if (active < 0) {
            log_error("check pool %s active: %s", name ? name : "unknown", virGetLastErrorMessage());
            virStoragePoolFree(pool);
            continue;
        }
        if (active == 0) {
            if (virStoragePoolCreate(pool, VIR_STORAGE_POOL_CREATE_NORMAL) < 0) {
                log_error("create pool %s: %s", name ? name : "unknown", virGetLastErrorMessage());
                virStoragePoolFree(pool);
                continue;
            }
        }
        if (virStoragePoolRefresh(pool, 0) < 0) {
            log_error("refresh pool %s: %s", name ? name : "unknown", virGetLastErrorMessage());
        }
        virStoragePoolFree(pool);
    }
    free(pools);
}
