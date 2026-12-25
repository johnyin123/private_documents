#define G_ENV_DEF
#include "global.h"
#include <time.h>
#include <libvirt/libvirt.h>
#include <libxml/parser.h>
#include <libxml/xpath.h>
#include <libxml/xmlsave.h>
#include "virt_oper.h"
#include "virt_domain.h"
static size_t dump_node_xml(xmlNodePtr node, char *dst, size_t dst_size) {
    if (!node || !dst || dst_size == 0) return 0;
    xmlBufferPtr buf = xmlBufferCreate();
    if (!buf) { return 0; }
    int copied = xmlNodeDump(buf, node->doc, node, 0, 0); /* last 0 = no formatting */
    if (copied > 0) {
        copied = CPY_MEM_STR(dst, dst_size, xmlBufferContent(buf), copied);
        if (copied < 0 || (size_t)copied >= dst_size) { copied = 0; }
    }
    xmlBufferFree(buf);
    return (copied > 0) ? (size_t)copied : 0;
}
static int xpath_copy_str(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr, char *dst, size_t dst_size) {
    if (!dst || dst_size == 0) { return -1; }
    int copied = 0;
    dst[0] = '\0';
    ctx->node = base;
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval && obj->nodesetval->nodeNr > 0) {
        xmlNodePtr node = obj->nodesetval->nodeTab[0];
        if (node->children && node->children->content) {
            copied = STR_CPY(dst, dst_size, (const char *)node->children->content);
            if (copied <= 0 || (size_t)copied >= dst_size) { copied = -1; log_error("%s STR_CPY ERROR", expr); }
        }
    }
    if (obj) { xmlXPathFreeObject(obj); }
    ctx->node = NULL;
    return copied;
}
static uint64_t xpath_get_u64(xmlXPathContextPtr ctx, const char *expr, uint32_t fallback) {
    char buf[32];
    if (xpath_copy_str(ctx, NULL, expr, buf, sizeof(buf)) <= 0) { return fallback; }
    return (buf[0] != '\0') ? (uint32_t)strtoul(buf, NULL, 10) : fallback;
}
static time_t xpath_get_time(xmlXPathContextPtr ctx, const char *expr, time_t fallback) {
    char buf[32];
    struct tm tm = {0};
    if (xpath_copy_str(ctx, NULL, expr, buf, sizeof(buf)) <= 0) { return fallback; }
    char *end = strptime(buf, "%Y-%m-%d %H:%M:%S", &tm);
    if (!end || *end != '\0') { return fallback; }
    tm.tm_isdst = -1;
    time_t ts = mktime(&tm);
    return (ts != (time_t)-1) ? ts : fallback;
}
static void pick_next_dev(uint32_t mask, const char *prefix, int max_devs, char out[DISK_DEV_LEN]) {
    for (int i = 0; i < max_devs; i++) {
        if ((mask & (1U << i)) == 0) {
            int n = snprintf(out, DISK_DEV_LEN, "%s%c", prefix, 'a' + i);
            if (n <= 0 || (size_t)n >= DISK_DEV_LEN) { log_error("pick_next_dev STR_CPY ERROR"); }
            return;
        }
    }
    out[0] = '\0';
}
EXPORT_API int get_domain_info(struct virt_ctx *ctx, struct domain_t *out) {
    if (!ctx || !ctx->domain || !out) { return -1; }
    int len, ret_val = 0;
    char buf[64];
    memset(out, 0, sizeof(*out));
    virDomainInfo info;
    if (virDomainGetInfo(ctx->domain, &info) == 0) {
        out->state   = info.state;
        out->curcpu  = info.nrVirtCpu;
        out->curmem  = (uint32_t)info.memory;
        out->maxmem  = (uint32_t)info.maxMem;
    }
    char *xml_desc = virDomainGetXMLDesc(ctx->domain, VIR_DOMAIN_XML_SECURE);
    if (!xml_desc) { return -2; }
    xmlDocPtr xml_doc = xmlReadMemory(xml_desc, (int)strlen(xml_desc), "domain.xml", NULL, 0);
    free(xml_desc);
    if (!xml_doc) { return -3; };
    xmlXPathContextPtr xml_ctx = xmlXPathNewContext(xml_doc);
    if (!xml_ctx) { ret_val = -4; goto out_xml_doc; }
    //xmlXPathRegisterNs(xml_ctx, BAD_CAST "mdconfig", BAD_CAST "urn:iso-meta");
    xpath_copy_str(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_ipaddr']", out->meta.vm_ipaddr, sizeof(out->meta.vm_ipaddr));
    xpath_copy_str(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_gateway']", out->meta.vm_gateway, sizeof(out->meta.vm_gateway));
    out->meta.vm_create = xpath_get_time(xml_ctx, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_create']", 0);
    xpath_copy_str(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_creater']", out->meta.vm_creater, sizeof(out->meta.vm_creater));
    /* Domain-level fields */
    xpath_copy_str(xml_ctx, NULL, "/domain/uuid",        out->uuid, sizeof(out->uuid));
    xpath_copy_str(xml_ctx, NULL, "/domain/description", out->desc, sizeof(out->desc));
    out->maxcpu = (uint16_t)xpath_get_u64(xml_ctx, "/domain/vcpu", 0);
    out->curcpu = (uint16_t)xpath_get_u64(xml_ctx, "/domain/vcpu/@current", 0);
    out->maxmem = (uint32_t)xpath_get_u64(xml_ctx, "/domain/memory", 0);
    out->curmem = (uint32_t)xpath_get_u64(xml_ctx, "/domain/currentMemory", 0);
    /* Parse first <graphics> element directly */
    if ((len = xpath_copy_str(xml_ctx, NULL, "/domain/devices/graphics[1]/@type", buf, sizeof(buf)))>0) { out->graphics.type = GFX_TYPE_CODE(buf, len); }
    if (xpath_copy_str(xml_ctx, NULL, "/domain/devices/graphics[1]/@listen", out->graphics.listen, sizeof(out->graphics.listen)) <= 0) {
        xpath_copy_str(xml_ctx, NULL, "/domain/devices/graphics[1]/listen/@address", out->graphics.listen, sizeof(out->graphics.listen));
    }
    out->graphics.port = (uint16_t)xpath_get_u64(xml_ctx, "/domain/devices/graphics[1][@port > 0]/@port", 0);
    /* 1. Parse all <disk> elements */
    uint32_t vd_mask = 0, hd_mask = 0, sd_mask = 0;
    xmlXPathObjectPtr disks_obj = xmlXPathEvalExpression(BAD_CAST "//devices/disk", xml_ctx);
    if (disks_obj && disks_obj->nodesetval) {
        out->disk_count = disks_obj->nodesetval->nodeNr;
        if (out->disk_count > MAX_DISKS) out->disk_count = MAX_DISKS;
        for (int i = 0; i < out->disk_count; i++) {
            xmlNodePtr disk_node = disks_obj->nodesetval->nodeTab[i];
            if ((len = xpath_copy_str(xml_ctx, disk_node, "@device", buf, sizeof(buf)))>0) { out->disks[i].device = DISK_DEVICE_CODE(buf, len); }
            if ((len = xpath_copy_str(xml_ctx, disk_node, "@type", buf, sizeof(buf)))>0) { out->disks[i].type = DISK_TYPE_CODE(buf, len); }
            if ((len = xpath_copy_str(xml_ctx, disk_node, "target/@bus", buf, sizeof(buf)))>0) { out->disks[i].bus = DISK_BUS_CODE(buf, len); }
            xpath_copy_str(xml_ctx, disk_node, "target/@dev",  out->disks[i].dev, sizeof(out->disks[i].dev));
            xpath_copy_str(xml_ctx, disk_node, "source/@file | source/@dev | source/@name", out->disks[i].vol, sizeof(out->disks[i].vol));
            dump_node_xml(disk_node, out->disks[i].xml, sizeof(out->disks[i].xml));
            const char *d = out->disks[i].dev;
            if (d[0] && d[1] && d[2] >= 'a' && d[2] <= 'z' && d[3] == '\0') {
                uint32_t bit = 1U << (d[2] - 'a');
                if (d[0] == 'v' && d[1] == 'd') vd_mask |= bit;
                else if (d[0] == 'h' && d[1] == 'd') hd_mask |= bit;
                else if (d[0] == 's' && d[1] == 'd') sd_mask |= bit;
            }
        }
    }
    if (disks_obj) { xmlXPathFreeObject(disks_obj); }
    /* Compute next free target dev names for each bus */
    pick_next_dev(vd_mask, "vd", 26, out->last_virtio);
    pick_next_dev(sd_mask, "sd", 26, out->last_sata);
    pick_next_dev(hd_mask, "hd", 4,  out->last_ide);
    /* 2. Parse all <interface> elements */
    xmlXPathObjectPtr nets_obj = xmlXPathEvalExpression(BAD_CAST "//devices/interface", xml_ctx);
    if (nets_obj && nets_obj->nodesetval) {
        out->net_count = nets_obj->nodesetval->nodeNr;
        if (out->net_count > MAX_NETS) out->net_count = MAX_NETS;
        for (int i = 0; i < out->net_count; i++) {
            xmlNodePtr net_node = nets_obj->nodesetval->nodeTab[i];
            if ((len = xpath_copy_str(xml_ctx, net_node, "@type", buf, sizeof(buf)))>0) { out->nets[i].type = NET_TYPE_CODE(buf, len); }
            if ((len = xpath_copy_str(xml_ctx, net_node, "model/@type",buf, sizeof(buf)))>0) { out->nets[i].model = NET_MODEL_CODE(buf, len); }
            xpath_copy_str(xml_ctx, net_node, "target/@dev",  out->nets[i].dev,   sizeof(out->nets[i].dev));
            xpath_copy_str(xml_ctx, net_node, "mac/@address", out->nets[i].mac,   sizeof(out->nets[i].mac));
            dump_node_xml(net_node, out->nets[i].xml, sizeof(out->nets[i].xml));
        }
    }
    if (nets_obj) { xmlXPathFreeObject(nets_obj); }
    xmlXPathFreeContext(xml_ctx);
out_xml_doc:
    xmlFreeDoc(xml_doc);
    return ret_val;
}
LIB_INIT static void Initializer() {
    const char* env_val = getenv("TRACE");
    if(env_val) g_env.trace_level = atoi(env_val);
    log_debug("Library initialized!\n");
}
LIB_DEINIT static void Deinitializer() {
    log_debug("Library deinitialized!\n");
}
