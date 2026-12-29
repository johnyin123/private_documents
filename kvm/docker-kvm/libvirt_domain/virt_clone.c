#include <stdarg.h>
#include <stdio.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libxml/xpath.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include "virt_oper.h"
#include "utils.h"
#define VOL_PRE      3
#define NEW_DISK_FMT %.*s_%s.clone
#define min(a, b)    ((a) < (b) ? (a) : (b))

#define XML_ERROR()   do { const xmlError *err = xmlGetLastError(); if (err != NULL) { log_error("XML parse failed (code %d) at line %d, col %d: %s", err->code, err->line, err->int2, err->message); } else { log_error("XML parse failed: unknown error (possibly out of memory)"); } } while (0)
struct cloned_disk_t { str_view_t old_vol; char *new_path; virStorageVolPtr vol; };
static str_view_t get_filename(str_view_t path) {
    if (!path.ptr || path.len == 0) { return (str_view_t){ path.ptr, 0 }; }
    for (size_t i = path.len; i > 0; i--) {
        if (path.ptr[i - 1] == '/') { return (str_view_t){ .ptr = &path.ptr[i], .len = path.len - i }; }
    }
    return path;
}
static virStorageVolPtr clone_volume(virConnectPtr conn, const struct disk_t *disk, const char *new_uuid, char **out_new_path) {
    char buf[512];
    CPY_MEM_STR(buf, sizeof(buf), disk->vol.ptr, disk->vol.len);
    virStorageVolPtr src_vol = virStorageVolLookupByPath(conn, buf);
    if (!src_vol) { log_error("clone[%s] %.*s: %s", new_uuid, (int)disk->vol.len, disk->vol.ptr, virGetLastErrorMessage()); return NULL; }
    virStoragePoolPtr pool = virStoragePoolLookupByVolume(src_vol);
    if (!pool) {
        log_error("clone[%s] %.*s: %s", new_uuid, (int)disk->vol.len, disk->vol.ptr, virGetLastErrorMessage());
        virStorageVolFree(src_vol);
        return NULL;
    }
    str_view_t fname = get_filename(disk->vol);
    int n = snprintf(buf, sizeof(buf), "<volume><name>" XSTR(NEW_DISK_FMT) "</name><target><format type='%s'/></target></volume>", (int)min(VOL_PRE, fname.len), fname.ptr, new_uuid, DISK_FORMAT_STR(disk->fmt));
    virStorageVolPtr new_vol = NULL;
    if (n > 0 && (size_t)n < sizeof(buf)) {
        new_vol = virStorageVolCreateXMLFrom(pool, buf, src_vol, 0);
    }
    virStoragePoolFree(pool);
    virStorageVolFree(src_vol);
    if (!new_vol) { return NULL; }
    *out_new_path = virStorageVolGetPath(new_vol);
    if (!*out_new_path) {
        log_error("clone[%s] %.*s: %s", new_uuid, (int)disk->vol.len, disk->vol.ptr, virGetLastErrorMessage());
        virStorageVolDelete(new_vol, 0);
        virStorageVolFree(new_vol);
        return NULL;
    }
    return new_vol;
}
static void xpath_set_content(xmlXPathContextPtr ctx, const char *expr, const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof(buf)) { return; }
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval) {
        for (int i = 0; i < obj->nodesetval->nodeNr; i++) {
            xmlNodeSetContent(obj->nodesetval->nodeTab[i], BAD_CAST buf);
        }
    }
    if (obj) xmlXPathFreeObject(obj);
}
static char *rewrite_domain_xml(const char *xml_str, const char *new_uuid, const struct cloned_disk_t *disks, int count) {
    xmlDocPtr doc = xmlReadMemory(xml_str, strlen(xml_str), "noname.xml", NULL, 0);
    if (!doc) { XML_ERROR(); return NULL; }
    xmlXPathContextPtr ctx = xmlXPathNewContext(doc);
    if (!ctx) {
        XML_ERROR();
        xmlFreeDoc(doc);
        return NULL;
    }
    xpath_set_content(ctx, "/domain/name", "clone_vm_%s", new_uuid);
    xpath_set_content(ctx, "/domain/uuid", "%s", new_uuid);
    xpath_set_content(ctx, "/domain/description", "clone_%s", new_uuid);
    xpath_set_content(ctx, "/domain/sysinfo[@type='smbios']/system/entry[@name='uuid']", "%s", new_uuid);
    xmlXPathObjectPtr macs = xmlXPathEvalExpression(BAD_CAST "/domain/devices/interface/mac", ctx);
    if (macs && macs->nodesetval) {
        for (int i = 0; i < macs->nodesetval->nodeNr; i++) {
            xmlNodePtr mac = macs->nodesetval->nodeTab[i];
            xmlUnlinkNode(mac);
            xmlFreeNode(mac);
        }
    }
    if (macs) { xmlXPathFreeObject(macs); }
    int err = 0;
    xmlXPathObjectPtr sources = xmlXPathEvalExpression(BAD_CAST "/domain/devices/disk[@device='disk']/source", ctx);
    if (sources && sources->nodesetval) {
        for (int i = 0; i < sources->nodesetval->nodeNr; i++) {
            xmlNodePtr src = sources->nodesetval->nodeTab[i];
            xmlChar *old_file = xmlGetProp(src, BAD_CAST "file");
            if (!old_file) { err = -1; break; }
            size_t len = strlen((char *)old_file);
            const char *new_path = NULL;
            for (int j = 0; j < count; j++) {
                if (disks[j].old_vol.len == len &&
                    memcmp(disks[j].old_vol.ptr, old_file, len) == 0) {
                    new_path = disks[j].new_path;
                    break;
                }
            }
            xmlFree(old_file);
            if (!new_path) { err = -2; break; }
            xmlSetProp(src, BAD_CAST "file", BAD_CAST new_path);
        }
    }
    if (sources) xmlXPathFreeObject(sources);
    xmlXPathFreeContext(ctx);
    if (err < 0) {
        XML_ERROR();
        xmlFreeDoc(doc);
        return NULL;
    }
    xmlChar *out_xml = NULL;
    int size = 0;
    xmlDocDumpFormatMemory(doc, &out_xml, &size, 1);
    xmlFreeDoc(doc);
    return (char *)out_xml;
}
EXPORT_API int virt_clone(struct virt_ctx *ctx, const char *new_uuid) {
    if (!ctx || !ctx->domain || !new_uuid ) { return -1; }
    int ret = -1, cloned = 0;
    struct domain_t out = {0};
    struct cloned_disk_t disks[MAX_DISKS] = {0};
    char *src_xml = NULL, *dst_xml = NULL;
    virDomainPtr dst_dom = NULL;
    if (get_domain_info(ctx, &out) < 0) { return -1; }
    if (out.state != VIR_DOMAIN_SHUTOFF) { return -2; }
    refresh_all_pool(ctx);
    for (int i = 0; i < out.disk_count; i++) {
        if (out.disks[i].type != D_DEV_DISK) { continue; }
        disks[cloned].old_vol = out.disks[i].vol;
        disks[cloned].vol = clone_volume((virConnectPtr)ctx->virt_conn, &out.disks[i], new_uuid, &disks[cloned].new_path);
        if (!disks[cloned].vol) { ret = -3; goto cleanup; }
        cloned++;
    }
    if (!(src_xml = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_INACTIVE | VIR_DOMAIN_XML_SECURE))) {
        log_error("clone[%s] : %s", new_uuid, virGetLastErrorMessage());
        ret = -4; goto cleanup;
    }
    if (!(dst_xml = rewrite_domain_xml(src_xml, new_uuid, disks, cloned))) {
        ret = -5; goto cleanup;
    }
    if (!(dst_dom = virDomainDefineXML((virConnectPtr)ctx->virt_conn, dst_xml))) {
        log_error("clone[%s] : %s", new_uuid, virGetLastErrorMessage());
        ret = -6; goto cleanup;
    }
    ret = 0;
cleanup:
    if (dst_dom) virDomainFree(dst_dom);
    if (dst_xml) xmlFree(dst_xml);
    if (src_xml) free(src_xml);
    for (int i = 0; i < cloned; i++) {
        if (ret != 0) virStorageVolDelete(disks[i].vol, 0);
        virStorageVolFree(disks[i].vol);
        free(disks[i].new_path);
    }
    return ret;
}
