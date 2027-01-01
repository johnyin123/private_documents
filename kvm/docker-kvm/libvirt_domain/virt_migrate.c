#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include "virt_oper.h"
#include "utils.h"
EXPORT_API bool virt_migrate(struct virt_ctx *src_ctx, struct virt_ctx *dst_ctx) {
    if (!src_ctx || !src_ctx->virt_conn || !src_ctx->domain || !dst_ctx || !dst_ctx->virt_conn) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_MIGRATE_PERSIST_DEST | VIR_MIGRATE_UNDEFINE_SOURCE;
    if (guest_is_running(src_ctx)) { flags |= VIR_MIGRATE_LIVE; }
    else { flags |= VIR_MIGRATE_OFFLINE; }
    virDomainPtr dst_dom = virDomainMigrate3((virDomainPtr)src_ctx->domain, (virConnectPtr)dst_ctx->virt_conn, NULL, 0, flags);
    if (dst_dom == NULL) { SET_VIR_ERROR("DomainMigrate3(%s)", src_ctx->uuid); return false; }
    virDomainFree(dst_dom);
    return true;
}
