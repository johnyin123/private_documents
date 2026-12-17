#include "virt_oper.h"
#include "utils.h"
#include <string.h>
bool init_virt() {
    if (virInitialize() < 0) { log_error("libvirt init failed"); return false; }
    if (virEventRegisterDefaultImpl() < 0) { log_error("libvirt register evloop: %s", virGetLastErrorMessage()); return false; }
    return true;
}
bool guest_is_running(struct virt_ctx *ctx) {
    int state = 0, reason = 0;
    if (virDomainGetState(ctx->domain, &state, &reason, 0) < 0) { return false; }
    return state == VIR_DOMAIN_RUNNING || state == VIR_DOMAIN_PAUSED;
}
void virt_ctx_cleanup(struct virt_ctx *ctx) {
    if (ctx->domain) { virDomainFree(ctx->domain); }
    if (ctx->virt_conn) { virConnectClose(ctx->virt_conn); }
}
bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid) {
    *ctx = (struct virt_ctx){0};
    STR_CPY(ctx->uuid, sizeof(ctx->uuid), uuid);
    if ((ctx->virt_conn = virConnectOpen(uri)) == NULL) {
        return false;
    }
    if ((ctx->domain = virDomainLookupByUUIDString(ctx->virt_conn, uuid)) == NULL) {
        return false;
    }
    return true;
}
bool virt_attach(struct virt_ctx *ctx, const char *xml) {
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainAttachDeviceFlags(ctx->domain, xml, flags) < 0) {
        return false;
    }
    return true;
}
