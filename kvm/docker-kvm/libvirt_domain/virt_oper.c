#include "utils.h"
#include "virt_oper.h"
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <libxml/parser.h>
#include <libxml/xpath.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef BUILDING_LIBRARY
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
void set_lasterror(const char *fmt, ...) {
    if (fmt == NULL) { last_error_buf[0] = '\0'; return; }
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(last_error_buf, sizeof(last_error_buf), fmt, args);
    va_end(args);
    if (written < 0) { snprintf(last_error_buf, sizeof(last_error_buf), "error formatting message"); }
}
EXPORT_API bool guest_is_running(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    int state = 0, reason = 0;
    if (virDomainGetState((virDomainPtr)ctx->domain, &state, &reason, 0) < 0) { return false; }
    return state == VIR_DOMAIN_RUNNING || state == VIR_DOMAIN_PAUSED;
}
EXPORT_API void virt_ctx_cleanup(struct virt_ctx *ctx) {
    for (int i = 0; i < ctx->snapshot_count; i++) { free(ctx->snapshot_names[i]); }
    if (ctx->xml_doc) { xmlFreeDoc((xmlDocPtr)ctx->xml_doc); }
    if (ctx->domain) { virDomainFree((virDomainPtr)ctx->domain); }
    if (ctx->conn) { virConnectClose((virConnectPtr)ctx->conn); }
    *ctx = (struct virt_ctx){0};
}
EXPORT_API bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid) {
    if (!uri || !ctx) { set_lasterror("NULL pointer"); return false; }
    *ctx = (struct virt_ctx){0};
    if ((ctx->conn = virConnectOpen(uri)) == NULL) { return false; }
    if (uuid) {
        if ((ctx->domain = virDomainLookupByUUIDString((virConnectPtr)ctx->conn, uuid)) == NULL) {
            SET_VIR_ERROR("virt_ctx_init %s", uuid);
            return false;
        }
    }
    return true;
}
EXPORT_API bool virt_node_info(struct virt_ctx *ctx, struct nodeinfo_t *info) {
    if (!ctx || !info) { set_lasterror("NULL pointer"); return false; }
    virNodeInfo node_info;
    if (virNodeGetInfo((virConnectPtr)ctx->conn, &node_info) < 0) { SET_VIR_ERROR("virt_node_info"); return false; }
    STR_CPY(info->model, sizeof(info->model), node_info.model);
    info->memory  = node_info.memory;
    info->cpus    = node_info.cpus;
    info->mhz     = node_info.mhz;
    info->nodes   = node_info.nodes;
    info->sockets = node_info.sockets;
    info->cores   = node_info.cores;
    info->threads = node_info.threads;
    if ((info->active  = virConnectNumOfDefinedDomains((virConnectPtr)ctx->conn)) < 0) { SET_VIR_ERROR("virt_node_info NumDefinedDomains"); return false; }
    char *hostname = virConnectGetHostname((virConnectPtr)ctx->conn);
    if (hostname == NULL) { SET_VIR_ERROR("virt_node_info GetHostname"); return false; }
    STR_CPY(info->hostname, sizeof(info->hostname), hostname);
    free(hostname);
    unsigned long long free_bytes = virNodeGetFreeMemory((virConnectPtr)ctx->conn);
    if (free_bytes == 0) { SET_VIR_ERROR("virt_node_info GetFreeMem"); return false; }
    info->freemem = free_bytes / (1024ULL * 1024ULL);
    if ((info->totalvm = virConnectListAllDomains((virConnectPtr)ctx->conn, NULL, 0)) < 0) { SET_VIR_ERROR("virt_node_info totalvm"); return false; }
    return true;
}
static int dom_obj_count(struct virt_ctx *ctx, const char *expr) {
    char *xml_desc = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_SECURE);
    if (!xml_desc) { SET_VIR_ERROR("virDomainGetXMLDesc"); return 0; }
    xmlDocPtr xml_doc = xmlReadMemory(xml_desc, (int)strlen(xml_desc), "domain.xml", NULL, 0);
    free(xml_desc);
    if (!xml_doc) { SET_XML_ERROR("xmlReadMemory"); return 0; };
    xmlXPathContextPtr xml_ctx = xmlXPathNewContext(xml_doc);
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, xml_ctx);
    int count = obj ?  obj->nodesetval->nodeNr: 0;
    if (obj) { xmlXPathFreeObject(obj); }
    xmlFreeDoc(xml_doc);
    xmlXPathFreeContext(xml_ctx);
    return count;
}
static bool check_node(const char *xml, const char *str) {
    xmlDocPtr doc = xmlReadMemory(xml, (int)strlen(xml), "noname.xml", NULL, 0);
    if (doc == NULL) { return false; }
    xmlNodePtr cur = xmlDocGetRootElement(doc);
    bool state = false;
    if (cur != NULL && cur->type == XML_ELEMENT_NODE) {
        if (xmlStrEqual(cur->name, BAD_CAST str)) { state = true; }
    }
    xmlFreeDoc(doc);
    return state;
}
EXPORT_API bool virt_attach(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !ctx->conn || !ctx->domain || !xml) { set_lasterror("NULL pointer"); return false; }
    if (check_node(xml, "disk")) {
        if (dom_obj_count(ctx, "//devices/disk") >= MAX_DISKS) { set_lasterror("Max(%d) disk exceed", MAX_DISKS); return false; }
    }
    else if (check_node(xml, "interface")) {
        if (dom_obj_count(ctx, "//devices/interface") >= MAX_NETS) { set_lasterror("Max(%d) net exceed", MAX_NETS); return false; }
    }
    else { set_lasterror("dev unknown"); return false; }
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainAttachDeviceFlags((virDomainPtr)ctx->domain, xml, flags) < 0) {
        log_error("virt_attach error:%s", xml);
        SET_VIR_ERROR("virt_attach");
        return false;
    }
    return true;
}
EXPORT_API bool virt_detach(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !ctx->conn || !ctx->domain || !xml) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainDetachDeviceFlags((virDomainPtr)ctx->domain, xml, flags) < 0) {
        log_error("virt_detach error:%s", xml);
        SET_VIR_ERROR("virt_detach");
        return false;
    }
    return true;
}
EXPORT_API bool virt_domxml(struct virt_ctx *ctx, char *out, size_t len) {
    if (!ctx || !ctx->conn || !ctx->domain || !out) { set_lasterror("NULL pointer"); return false; }
    char *xml = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_INACTIVE);
    if (!xml) { log_error("virt_domxml error"); SET_VIR_ERROR("virt_domxml"); return false; }
    int n = STR_CPY(out, len, xml);
    if (n <= 0 || (size_t)n >= len) { set_lasterror("virt_domxml (buf need %d)", (int)strlen(xml)); }
    free(xml);
    return (n>0 && len>(size_t)n);
}
EXPORT_API bool virt_define(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !xml) { set_lasterror("NULL pointer"); return false; }
    virDomainPtr dom = virDomainDefineXML((virConnectPtr)ctx->conn, xml);
    if (dom == NULL) { log_error("define error: %s", xml); SET_VIR_ERROR("virt_attach"); return false; }
    return true;
}
EXPORT_API bool virt_destroy(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain) { set_lasterror("NULL pointer"); return false; }
    if ((guest_is_running(ctx)) && (virDomainDestroy((virDomainPtr)ctx->domain) < 0)) { log_error("destroy error"); SET_VIR_ERROR("virt_destroy"); return false; }
    unsigned int flags = VIR_DOMAIN_UNDEFINE_NVRAM | VIR_DOMAIN_UNDEFINE_MANAGED_SAVE | VIR_DOMAIN_UNDEFINE_SNAPSHOTS_METADATA;
    if (virDomainUndefineFlags((virDomainPtr)ctx->domain, flags) < 0) { log_error("undefine error"); SET_VIR_ERROR("virt_undefine"); return false; }
    return true;
}
EXPORT_API bool virt_vol_del(struct virt_ctx *ctx, const char *path) {
    if (!ctx || !ctx->conn || !ctx->domain || !path) { set_lasterror("NULL pointer"); return false; }
    virStorageVolPtr vol = virStorageVolLookupByPath((virConnectPtr)ctx->conn, path);
    if (vol == NULL) { log_error("vol find error: %s", path); SET_VIR_ERROR("vol_find"); return false; }
   if (virStorageVolDelete(vol, VIR_STORAGE_VOL_DELETE_NORMAL) < 0) { log_error("vol delete error: %s", path); SET_VIR_ERROR("vol_delete"); return false; }
    return true;
}
EXPORT_API void refresh_all_pool(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn) return;
    virStoragePoolPtr *pools = NULL;
    int num_pools = virConnectListAllStoragePools((virConnectPtr)ctx->conn, &pools, 0);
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
EXPORT_API bool virt_start(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    if (virDomainCreate((virDomainPtr)ctx->domain) < 0) { SET_VIR_ERROR("virt_start"); return false; }
    return true;
}
EXPORT_API bool virt_stop(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    /* Graceful Shutdown */
    if (virDomainShutdown((virDomainPtr)ctx->domain) < 0) { SET_VIR_ERROR("virt_stop"); return false; }
    return true;
}
EXPORT_API bool virt_poweroff(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    /* immediate power-off */
    if (virDomainDestroy((virDomainPtr)ctx->domain) < 0) { SET_VIR_ERROR("virt_poweroff"); return false; }
    return true;
}
EXPORT_API bool virt_reset(struct virt_ctx *ctx) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    if (virDomainReset((virDomainPtr)ctx->domain, 0) < 0) { SET_VIR_ERROR("virt_reset"); return false; }
    return true;
}
EXPORT_API bool virt_setcpu(struct virt_ctx *ctx, unsigned int vcpus) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainSetVcpusFlags((virDomainPtr)ctx->domain, vcpus, flags) < 0) { SET_VIR_ERROR("virt_setcpu"); return false; }
    return true;
}
EXPORT_API bool virt_setmem(struct virt_ctx *ctx, unsigned int mem_mb) {
    if (!ctx || !ctx->conn || !ctx->domain ) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    unsigned long mem_kb = mem_mb * 1024;
    if (virDomainSetMemoryFlags((virDomainPtr)ctx->domain, mem_kb, flags) < 0) { SET_VIR_ERROR("virt_setmem"); return false; }
    return true;
}
EXPORT_API bool virt_setdesc(struct virt_ctx *ctx, const char *desc) {
    if (!ctx || !ctx->conn || !ctx->domain || !desc) { set_lasterror("NULL pointer"); return false; }
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainSetMetadata((virDomainPtr)ctx->domain, VIR_DOMAIN_METADATA_DESCRIPTION, desc, NULL, NULL, flags) < 0) { SET_VIR_ERROR("virt_setdesc"); return false; }
    return true;
}
EXPORT_API bool virt_setmeta(struct virt_ctx *ctx, const char *xml) {
    if (!ctx || !ctx->conn || !ctx->domain || !xml) { set_lasterror("NULL pointer"); return false; }
    const char *key = "mdconfig";
    const char *uri = "urn:iso-meta";
    unsigned int flags = VIR_DOMAIN_AFFECT_CONFIG;
    if (guest_is_running(ctx)) { flags |= VIR_DOMAIN_AFFECT_LIVE; }
    if (virDomainSetMetadata((virDomainPtr)ctx->domain, VIR_DOMAIN_METADATA_ELEMENT, xml, key, uri, flags)  < 0) { SET_VIR_ERROR("virt_metadata"); return false; }
    return true;
}
EXPORT_API int list_all_domains(struct virt_ctx *ctx, struct uuid_list_t *out, size_t out_len) {
    if (!ctx || !ctx->conn || !out || !out_len) { set_lasterror("NULL pointer"); return -1; }
    virDomainPtr *domains = NULL;
    int total = virConnectListAllDomains((virConnectPtr)ctx->conn, &domains, 0);
    if (total < 0) { SET_VIR_ERROR("list_all_domains"); return -1; }
    size_t written = 0;
    for (int i = 0; i < total; i++) {
        if (written < out_len && virDomainGetUUIDString(domains[i], out[written].uuid) == 0) {
            written++;
        }
        virDomainFree(domains[i]);
    }
    free(domains);
    return (int)written;
}
