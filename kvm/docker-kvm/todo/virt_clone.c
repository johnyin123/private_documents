#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libvirt/libvirt.h>
#include "virt_oper.h"
#include "utils.h"
#define VOL_PRE      3
#define NEW_DISK_FMT %.*s_%s.clone
#define min(a, b)    ((a) < (b) ? (a) : (b))
struct cloned_disk_t { str_view_t old_vol; char *new_path; virStorageVolPtr vol; };
static str_view_t get_filename(str_view_t path) {
    if (!path.ptr || path.len == 0) { return (str_view_t){ path.ptr, 0 }; }
    for (size_t i = path.len; i > 0; i--) {
        if (path.ptr[i - 1] == '/') { return (str_view_t){ .ptr = &path.ptr[i], .len = path.len - i }; }
    }
    return path;
}
static int has_attr(xmlNodePtr node, const char *attr, const char *expected) {
    xmlChar *val = xmlGetProp(node, BAD_CAST attr);
    int match = (val && xmlStrcmp(val, BAD_CAST expected) == 0);
    if (val) xmlFree(val);
    return match;
}
static xmlNodePtr find_child(xmlNodePtr parent, const char *name) {
    for (xmlNodePtr cur = parent->children; cur; cur = cur->next) {
        if (cur->type == XML_ELEMENT_NODE && xmlStrcmp(cur->name, BAD_CAST name) == 0) {
            return cur;
        }
    }
    return NULL;
}
static virStorageVolPtr clone_volume(virConnectPtr conn, const struct disk_t *disk, const char *new_uuid, char **out_new_path) {
    char buf[512];
    CPY_MEM_STR(buf, sizeof(buf), disk->vol.ptr, disk->vol.len);
    virStorageVolPtr src_vol = virStorageVolLookupByPath(conn, buf);
    if (!src_vol) { return NULL; }
    virStoragePoolPtr pool = virStoragePoolLookupByVolume(src_vol);
    if (!pool) {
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
        virStorageVolDelete(new_vol, 0);
        virStorageVolFree(new_vol);
        return NULL;
    }
    return new_vol;
}
static int rewrite_devices(xmlNodePtr devices, const struct cloned_disk_t *disks, int count) {
    for (xmlNodePtr dev = devices->children; dev; dev = dev->next) {
        if (dev->type != XML_ELEMENT_NODE) continue;
        if (xmlStrcmp(dev->name, BAD_CAST "disk") == 0 && has_attr(dev, "device", "disk")) {
            xmlNodePtr src = find_child(dev, "source");
            xmlChar *old_file = src ? xmlGetProp(src, BAD_CAST "file") : NULL;
            if (!old_file) { return -1; }
            size_t len = strlen((char *)old_file);
            const char *new_path = NULL;
            for (int i = 0; i < count; i++) {
                if (disks[i].old_vol.len == len &&
                    memcmp(disks[i].old_vol.ptr, old_file, len) == 0) {
                    new_path = disks[i].new_path;
                    break;
                }
            }
            xmlFree(old_file);
            if (!new_path) { return -2; }
            xmlSetProp(src, BAD_CAST "file", BAD_CAST new_path);
        } else if (xmlStrcmp(dev->name, BAD_CAST "interface") == 0) {
            xmlNodePtr mac = find_child(dev, "mac");
            if (mac) {
                xmlUnlinkNode(mac);
                xmlFreeNode(mac);
            }
        }
    }
    return 0;
}
static char *rewrite_domain_xml(const char *xml_str, const char *new_uuid, const struct cloned_disk_t *disks, int count) {
    xmlDocPtr doc = xmlReadMemory(xml_str, strlen(xml_str), "noname.xml", NULL, 0);
    if (!doc) { return NULL; }
    xmlNodePtr root = xmlDocGetRootElement(doc);
    for (xmlNodePtr cur = root ? root->children : NULL; cur; cur = cur->next) {
        if (cur->type != XML_ELEMENT_NODE) continue;
        if (xmlStrcmp(cur->name, BAD_CAST "name") == 0 ||
            xmlStrcmp(cur->name, BAD_CAST "uuid") == 0) {
            xmlNodeSetContent(cur, BAD_CAST new_uuid);
        } else if (xmlStrcmp(cur->name, BAD_CAST "sysinfo") == 0 && has_attr(cur, "type", "smbios")) {
            xmlNodePtr sys = find_child(cur, "system");
            for (xmlNodePtr e = sys ? sys->children : NULL; e; e = e->next) {
                if (e->type == XML_ELEMENT_NODE &&
                    xmlStrcmp(e->name, BAD_CAST "entry") == 0 && has_attr(e, "name", "uuid")) {
                    xmlNodeSetContent(e, BAD_CAST new_uuid);
                }
            }
        } else if (xmlStrcmp(cur->name, BAD_CAST "devices") == 0) {
            if (rewrite_devices(cur, disks, count) < 0) {
                xmlFreeDoc(doc);
                return NULL;
            }
        }
    }
    xmlChar *out_xml = NULL;
    int size = 0;
    xmlDocDumpFormatMemory(doc, &out_xml, &size, 1);
    xmlFreeDoc(doc);
    return (char *)out_xml;
}
EXPORT_API int virt_clone(struct virt_ctx *ctx, const char *new_uuid) {
    int ret = -1, cloned = 0;
    struct domain_t out = {0};
    struct cloned_disk_t disks[MAX_DISKS] = {0};
    char *src_xml = NULL, *dst_xml = NULL;
    virDomainPtr dst_dom = NULL;
    if (get_domain_info(ctx, &out) < 0) return -1;
    if (out.state != VIR_DOMAIN_SHUTOFF) return -2;
    for (int i = 0; i < out.disk_count; i++) {
        if (out.disks[i].type != D_DEV_DISK) continue;
        disks[cloned].old_vol = out.disks[i].vol;
        disks[cloned].vol = clone_volume((virConnectPtr)ctx->virt_conn, &out.disks[i], new_uuid, &disks[cloned].new_path);
        if (!disks[cloned].vol) { ret = -3; goto cleanup; }
        cloned++;
    }
    if (!(src_xml = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_INACTIVE | VIR_DOMAIN_XML_SECURE))) {
        ret = -4; goto cleanup;
    }
    if (!(dst_xml = rewrite_domain_xml(src_xml, new_uuid, disks, cloned))) {
        ret = -5; goto cleanup;
    }
    if (!(dst_dom = virDomainDefineXML((virConnectPtr)ctx->virt_conn, dst_xml))) {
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
