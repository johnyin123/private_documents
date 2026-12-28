#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include "virt_oper.h"
#include "utils.h"
#define VOL_PRE         3
#define min(a,b) ((a) < (b) ? (a) : (b))
#define  NEW_DISK_FMT   %.*s_%s.clone
str_view_t get_filename(str_view_t path) {
    if (path.ptr == NULL || path.len == 0) { return (str_view_t){ path.ptr, 0 }; }
    for (size_t i = path.len; i > 0; i--) {
        if (path.ptr[i - 1] == '/') {
            return (str_view_t){ .ptr = &path.ptr[i], .len = path.len - i };
        }
    }
    return path;
}
virStorageVolPtr clone_volume(virConnectPtr conn, const struct disk_t *disk, const char *new_uuid) {
    char buf[512];
    CPY_MEM_STR(buf, sizeof(buf), disk->vol.ptr, disk->vol.len);
    virStorageVolPtr src_vol = virStorageVolLookupByPath(conn, buf);
    if (!src_vol) { return NULL; }
    virStoragePoolPtr pool = virStoragePoolLookupByVolume(src_vol);
    if (!pool) { virStorageVolFree(src_vol); return NULL; }
    str_view_t newfile = get_filename(disk->vol);
    int n = snprintf(buf, sizeof(buf), "<volume><name>" XSTR(NEW_DISK_FMT) "</name><target><format type='%s'/></target></volume>", (int)min(VOL_PRE, newfile.len), newfile.ptr, new_uuid, DISK_FORMAT_STR(disk->fmt));
    if (n <= 0 || (size_t)n >= sizeof(buf)) { log_error("clone_volume snprintf ERROR"); }
    virStorageVolPtr new_vol = virStorageVolCreateXMLFrom(pool, buf, src_vol, 0);
    virStoragePoolFree(pool);
    virStorageVolFree(src_vol);
    return new_vol;
}
char *rewrite_domain_xml(const char *xml_str, const char *new_uuid) {
    char buf[512];
    xmlDocPtr doc = xmlReadMemory(xml_str, strlen(xml_str), "noname.xml", NULL, 0);
    if (!doc) return NULL;
    xmlNodePtr root = xmlDocGetRootElement(doc);
    for (xmlNodePtr cur = root->children; cur != NULL; ) {
        xmlNodePtr next = cur->next;
        if (cur->type == XML_ELEMENT_NODE) {
            if (xmlStrcmp(cur->name, BAD_CAST "name") == 0) {
                xmlNodeSetContent(cur, BAD_CAST new_uuid);
            } else if (xmlStrcmp(cur->name, BAD_CAST "uuid") == 0) {
                xmlNodeSetContent(cur, BAD_CAST new_uuid);
            } else if (xmlStrcmp(cur->name, BAD_CAST "devices") == 0) {
                for (xmlNodePtr dev = cur->children; dev != NULL; dev = dev->next) {
                    if (dev->type != XML_ELEMENT_NODE) continue;
                    // Update first disk source file
                    if (xmlStrcmp(dev->name, BAD_CAST "disk") == 0) {
                        for (xmlNodePtr dchild = dev->children; dchild != NULL; dchild = dchild->next) {
                            if (dchild->type == XML_ELEMENT_NODE && xmlStrcmp(dchild->name, BAD_CAST "source") == 0) {
                                xmlChar *old_file = xmlGetProp(cur, BAD_CAST "file");
                                if (!old_file) { return NULL; }
                                int n = snprintf(buf, sizeof(buf), XSTR(NEW_DISK_FMT), (int)strlen((char *)old_file), (char *)old_file, new_uuid);
                                xmlFree(old_file);
                                if (n <= 0 || (size_t)n >= sizeof(buf)) { log_error("clone snprintf ERROR"); }
                                xmlSetProp(dchild, BAD_CAST "file", BAD_CAST buf);
                            }
                        }
                    }
                    if (xmlStrcmp(dev->name, BAD_CAST "interface") == 0) {
                        for (xmlNodePtr ichild = dev->children; ichild != NULL; ) {
                            xmlNodePtr inext = ichild->next;
                            if (ichild->type == XML_ELEMENT_NODE &&
                                xmlStrcmp(ichild->name, BAD_CAST "mac") == 0) {
                                xmlUnlinkNode(ichild);
                                xmlFreeNode(ichild);
                            }
                            ichild = inext;
                        }
                    }
                }
            }
        }
        cur = next;
    }
    xmlChar *out_xml = NULL;
    int size = 0;
    xmlDocDumpFormatMemory(doc, &out_xml, &size, 1);
    xmlFreeDoc(doc);
    return (char *)out_xml; // Free with xmlFree()
}
EXPORT_API int virt_clone(struct virt_ctx *ctx, const char *new_uuid) {
    struct domain_t out;
    if (get_domain_info(ctx, &out) < 0) { return -1; }
    if (out.state != VIR_DOMAIN_SHUTOFF) { return -2; }
    for (int i=0;i<out.disk_count;i++) {
        if (out.disks[i].type != D_DEV_DISK) { continue; }
        virStorageVolPtr new_vol = clone_volume(ctx->virt_conn, &out.disks[i], new_uuid);
        if (!new_vol) { return -3; }
        char *new_disk_path = virStorageVolGetPath(new_vol);
        //virStorageVolDelete(new_vol, 0);
        virStorageVolFree(new_vol);
        if (!new_disk_path) { return -4; }
        free(new_disk_path);
    }
    char *src_xml = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_INACTIVE | VIR_DOMAIN_XML_SECURE);
    if (!src_xml) { return -5; }
    char *dst_xml = rewrite_domain_xml(src_xml, new_uuid);
    free(src_xml);
    if (!dst_xml) { return -6; }
    virDomainPtr dst_dom = virDomainDefineXML(ctx->virt_conn, dst_xml);
    xmlFree(dst_xml);
    if (!dst_dom) { return -7; }
    virDomainFree(dst_dom);
    return 0;
}
