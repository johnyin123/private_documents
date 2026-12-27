#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
// Helper: Clone a storage volume inside a libvirt storage pool
virStorageVolPtr clone_volume(virConnectPtr conn, const char *src_path, const char *new_vol_name) {
    virStorageVolPtr src_vol = virStorageVolLookupByPath(conn, src_path);
    if (!src_vol) return NULL;
    virStoragePoolPtr pool = virStoragePoolLookupByVolume(src_vol);
    if (!pool) {
        virStorageVolFree(src_vol);
        return NULL;
    }
    // Minimal volume XML for the clone (inherits format/capacity from src_vol)
    char vol_xml[512];
    snprintf(vol_xml, sizeof(vol_xml), "<volume><name>%s</name><target><format type='qcow2'/></target></volume>", new_vol_name);
    virStorageVolPtr new_vol = virStorageVolCreateXMLFrom(pool, vol_xml, src_vol, 0);
    virStoragePoolFree(pool);
    virStorageVolFree(src_vol);
    return new_vol;
}
// Helper: Update XML (<name>, remove <uuid> and <mac>, update disk <source>)
char *rewrite_domain_xml(const char *xml_str, const char *new_name, const char *new_disk_path) {
    xmlDocPtr doc = xmlReadMemory(xml_str, strlen(xml_str), "noname.xml", NULL, 0);
    if (!doc) return NULL;
    xmlNodePtr root = xmlDocGetRootElement(doc);
    for (xmlNodePtr cur = root->children; cur != NULL; ) {
        xmlNodePtr next = cur->next;
        if (cur->type == XML_ELEMENT_NODE) {
            if (xmlStrcmp(cur->name, (const xmlChar *)"name") == 0) {
                xmlNodeSetContent(cur, (const xmlChar *)new_name);
            } else if (xmlStrcmp(cur->name, (const xmlChar *)"uuid") == 0) {
                xmlUnlinkNode(cur);
                xmlFreeNode(cur);
            } else if (xmlStrcmp(cur->name, (const xmlChar *)"devices") == 0) {
                for (xmlNodePtr dev = cur->children; dev != NULL; dev = dev->next) {
                    if (dev->type != XML_ELEMENT_NODE) continue;
                    // Update first disk source file
                    if (xmlStrcmp(dev->name, (const xmlChar *)"disk") == 0) {
                        for (xmlNodePtr dchild = dev->children; dchild != NULL; dchild = dchild->next) {
                            if (dchild->type == XML_ELEMENT_NODE &&
                                xmlStrcmp(dchild->name, (const xmlChar *)"source") == 0) {
                                xmlSetProp(dchild, (const xmlChar *)"file", (const xmlChar *)new_disk_path);
                            }
                        }
                    }
                    // Strip MAC addresses so libvirt regenerates them
                    if (xmlStrcmp(dev->name, (const xmlChar *)"interface") == 0) {
                        for (xmlNodePtr ichild = dev->children; ichild != NULL; ) {
                            xmlNodePtr inext = ichild->next;
                            if (ichild->type == XML_ELEMENT_NODE &&
                                xmlStrcmp(ichild->name, (const xmlChar *)"mac") == 0) {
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
// Main clone function
EXPORT_API bool virt_clone(struct virt_ctx *ctx, const char *newuuid) {
    struct domain_t out;
    if (get_domain_info(ctx, &out) < 0) { return -1; }
    if (out.state != VIR_DOMAIN_SHUTOFF) { return -2; }
    // 2. Clone the storage volume
    virStorageVolPtr new_vol = clone_volume(conn, src_disk_path, dst_disk_name);
    if (!new_vol) {
        virDomainFree(ctx->domain);
        return -1;
    }
    char *new_disk_path = virStorageVolGetPath(new_vol);
    //virStorageVolDelete(new_vol, 0);
    virStorageVolFree(new_vol);
    if (!new_disk_path) {
        virDomainFree(ctx->domain);
        return -1;
    }
    // 3. Dump and rewrite domain XML
    char *src_xml = virDomainGetXMLDesc(ctx->domain, VIR_DOMAIN_XML_INACTIVE | VIR_DOMAIN_XML_SECURE);
    virDomainFree(ctx->domain);
    if (!src_xml) {
        free(new_disk_path);
        return -1;
    }
    char *dst_xml = rewrite_domain_xml(src_xml, dst_vm_name, new_disk_path);
    free(src_xml);
    free(new_disk_path);
    if (!dst_xml) return -1;
    // 4. Define the new cloned VM
    virDomainPtr dst_dom = virDomainDefineXML(conn, dst_xml);
    xmlFree(dst_xml);
    if (!dst_dom) return -1;
    virDomainFree(dst_dom);
    return 0;
}
