#include <stdlib.h>
#include "utils.h"
#include "virt_oper.h"
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
EXPORT_API bool virt_snapshot_add(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !ctx->conn || !ctx->domain || !xml) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_DOMAIN_SNAPSHOT_CREATE_ATOMIC;
    if (virDomainSnapshotNum((virDomainPtr)ctx->domain, 0) >= MAX_SNAPSHOT) { set_lasterror("Max(%d) snapshot exceed", MAX_SNAPSHOT); return false; }
    virDomainSnapshotPtr snap = virDomainSnapshotCreateXML((virDomainPtr)ctx->domain, xml, flags);
    if (!snap) { SET_VIR_ERROR("virt_snapshot"); return false; }
    virDomainSnapshotFree(snap);
    return true;
}
EXPORT_API bool virt_snapshot_del(struct virt_ctx *ctx, const char *name) {
    if (!ctx || !ctx->conn || !ctx->domain || !name) { set_lasterror("NULL pointer"); return false; }
    virDomainSnapshotPtr snap = virDomainSnapshotLookupByName((virDomainPtr)ctx->domain, name, 0);
    if (!snap) { SET_VIR_ERROR("snapshot lookup"); return false; }
    bool ret = true;
    if (virDomainSnapshotDelete(snap, 0) < 0) { ret = false; SET_VIR_ERROR("virt_snapshot_delete"); }
    virDomainSnapshotFree(snap);
    return ret;
}
EXPORT_API bool virt_snapshot_revert(struct virt_ctx *ctx, const char *name) {
    if (!ctx || !ctx->conn || !ctx->domain || !name) { set_lasterror("NULL pointer"); return false; }
    virDomainSnapshotPtr snap = virDomainSnapshotLookupByName((virDomainPtr)ctx->domain, name, 0);
    if (!snap) { SET_VIR_ERROR("snapshot lookup"); return false; }
    bool ret = true;
    if (virDomainRevertToSnapshot(snap, 0) < 0) { ret = false; SET_VIR_ERROR("virt_snapshot_revert"); }
    virDomainSnapshotFree(snap);
    return ret;
}
EXPORT_API bool virt_snapshot_list(struct virt_ctx *ctx, const char ***out_names, int *count) {
    if (!ctx || !ctx->conn || !ctx->domain || !out_names || !count) { set_lasterror("NULL pointer"); return false; }
    for (int i = 0; i < ctx->snapshot_count; i++) { free(ctx->snapshot_names[i]); }
    int n = virDomainSnapshotListNames((virDomainPtr)ctx->domain, ctx->snapshot_names, MAX_SNAPSHOT, 0);
    if (n < 0) { SET_VIR_ERROR("snapshot list"); return false; }
    ctx->snapshot_count = n;
    *count = n;
    *out_names = (const char **)ctx->snapshot_names;
    return true;
}
EXPORT_API bool virt_snapshot_curr(struct virt_ctx *ctx, char *out_name, size_t len) {
    if (!ctx || !ctx->conn || !ctx->domain || !out_name || len) { set_lasterror("NULL pointer"); return false; }
    virDomainSnapshotPtr snap = virDomainSnapshotCurrent((virDomainPtr)ctx->domain, 0);
    if (!snap) { SET_VIR_ERROR("snapshot current"); return false; }
    const char *name = virDomainSnapshotGetName(snap);
    if (!name) { SET_VIR_ERROR("snapshot current name"); }
    int written = STR_CPY(out_name, len, name ? name : "");
    virDomainSnapshotFree(snap);
    return (written > 0 && (size_t)written < len);
}
