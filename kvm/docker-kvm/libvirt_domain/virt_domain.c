#include <time.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <libxml/parser.h>
#include <libxml/xpath.h>
#include <libxml/xmlsave.h>
#include <stdlib.h>
#include "utils.h"
#include "virt_oper.h"
static str_view_t dump_node_xml(xmlNodePtr node) {
    str_view_t view = { NULL, 0 };
    if (!node) { return view; }
    xmlBufferPtr buf = xmlBufferCreate();
    if (!buf) { return view; }
    int len = xmlNodeDump(buf, node->doc, node, 0, 0);
    if (len > 0) {
        view.len = (size_t)len;
        /* Detaches the internal buffer without freeing the string; caller frees via xmlFree((void *)view.ptr) */
        view.ptr = (const char *)xmlBufferDetach(buf);
    }
    xmlBufferFree(buf);
    return view;
}
static str_view_t xpath_get_view(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr) {
    str_view_t view = { NULL, 0 };
    ctx->node = base;
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval && obj->nodesetval->nodeNr > 0) {
        xmlNodePtr node = obj->nodesetval->nodeTab[0];
        if (node->children && node->children->content) {
            view.ptr = (const char *)node->children->content;
            view.len = strlen(view.ptr);
        }
    }
    if (obj) xmlXPathFreeObject(obj);
    ctx->node = NULL;
    return view;
}
static uint64_t xpath_get_u64(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr, uint64_t fallback) {
    str_view_t v = xpath_get_view(ctx, base, expr);
    if (!v.ptr || v.len == 0) { return fallback; }
    char *end = NULL;
    uint64_t val = strtoull(v.ptr, &end, 10);
    return (end == v.ptr + v.len) ? val : fallback;
}
static time_t xpath_get_time(xmlXPathContextPtr ctx, const char *expr, time_t fallback) {
    str_view_t v = xpath_get_view(ctx, NULL, expr);
    if (!v.ptr || v.len == 0) { return fallback; }
    struct tm tm = {0};
    char *end = strptime(v.ptr, "%Y-%m-%d %H:%M:%S", &tm);
    if (!end || end != v.ptr + v.len) { return fallback; }
    tm.tm_isdst = -1; /* Use timegm(&tm) instead of mktime(&tm) if timestamp is UTC */
    time_t ts = mktime(&tm);
    return (ts != (time_t)-1) ? ts : fallback;
}
static void pick_next_dev(uint32_t mask, const char *prefix, int max_devs, char out[DISK_DEV_LEN]) {
    for (int i = 0; i < max_devs; i++) {
        if ((mask & (1U << i)) == 0) {
            int n = snprintf(out, DISK_DEV_LEN, "%s%c", prefix, 'a' + i);
            if (n <= 0 || (size_t)n >= DISK_DEV_LEN) { log_error("pick_next_dev snprintf ERROR"); }
            return;
        }
    }
    out[0] = '\0';
}
EXPORT_API bool get_domain_info(struct virt_ctx *ctx, struct domain_t *out) {
    if (!ctx || !ctx->domain || !out ) { set_lasterror("NULL pointer"); return false; }
    if (ctx->xml_doc) { xmlFreeDoc((xmlDocPtr)ctx->xml_doc); ctx->xml_doc = NULL; }
    str_view_t buf;
    *out = (struct domain_t){0};
    virDomainInfo info;
    if (virDomainGetInfo((virDomainPtr)ctx->domain, &info) == 0) {
        out->state   = info.state;
        out->curcpu  = info.nrVirtCpu;
        out->curmem  = (uint32_t)info.memory;
        out->maxmem  = (uint32_t)info.maxMem;
    }
    char *xml_desc = virDomainGetXMLDesc((virDomainPtr)ctx->domain, VIR_DOMAIN_XML_SECURE);
    if (!xml_desc) { SET_VIR_ERROR("virDomainGetXMLDesc %s", ctx->uuid); return false; }
    if (NULL == (ctx->xml_doc = xmlReadMemory(xml_desc, (int)strlen(xml_desc), "domain.xml", NULL, 0))) { SET_XML_ERROR("xmlReadMemory %s", ctx->uuid); }
    free(xml_desc);
    if (!ctx->xml_doc) { return false; };
    xmlXPathContextPtr xml_ctx = xmlXPathNewContext((xmlDocPtr)ctx->xml_doc);
    if (!xml_ctx) { SET_XML_ERROR("xmlXPathNewContext %s", ctx->uuid); return false; }
    //xmlXPathRegisterNs(xml_ctx, BAD_CAST "mdconfig", BAD_CAST "urn:iso-meta");
    out->meta.vm_ipaddr = xpath_get_view(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_ipaddr']");
    out->meta.vm_gateway = xpath_get_view(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_gateway']");
    out->meta.vm_create = xpath_get_time(xml_ctx, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_create']", 0);
    out->meta.vm_creater = xpath_get_view(xml_ctx, NULL, "/domain/metadata/*[local-name()='meta']/*[local-name()='vm_creater']");
    /* Domain-level fields */
    out->uuid = xpath_get_view(xml_ctx, NULL, "/domain/uuid");
    out->desc = xpath_get_view(xml_ctx, NULL, "/domain/description");
    out->maxcpu = (uint16_t)xpath_get_u64(xml_ctx, NULL, "/domain/vcpu", 0);
    out->curcpu = (uint16_t)xpath_get_u64(xml_ctx, NULL, "/domain/vcpu/@current", 0);
    out->maxmem = (uint32_t)xpath_get_u64(xml_ctx, NULL, "/domain/memory", 0);
    out->curmem = (uint32_t)xpath_get_u64(xml_ctx, NULL, "/domain/currentMemory", 0);
    /* Parse first <graphics> element directly */
    buf = xpath_get_view(xml_ctx, NULL, "/domain/devices/graphics[1]/@type");
    if (buf.ptr) { out->graphics.type = GFX_TYPE_CODE(buf.ptr, buf.len); }
    out->graphics.listen = xpath_get_view(xml_ctx, NULL, "/domain/devices/graphics[1]/@listen");
    if (!out->graphics.listen.ptr)  {
        out->graphics.listen = xpath_get_view(xml_ctx, NULL, "/domain/devices/graphics[1]/listen/@address");
    }
    out->graphics.port = (uint16_t)xpath_get_u64(xml_ctx, NULL, "/domain/devices/graphics[1][@port > 0]/@port", 0);
    /* 1. Parse all <disk> elements */
    uint32_t vd_mask = 0, hd_mask = 0, sd_mask = 0;
    xmlXPathObjectPtr disks_obj = xmlXPathEvalExpression(BAD_CAST "//devices/disk", xml_ctx);
    if (disks_obj && disks_obj->nodesetval) {
        out->disk_count = disks_obj->nodesetval->nodeNr;
        if (out->disk_count > MAX_DISKS) out->disk_count = MAX_DISKS;
        for (int i = 0; i < out->disk_count; i++) {
            xmlNodePtr disk_node = disks_obj->nodesetval->nodeTab[i];
            buf = xpath_get_view(xml_ctx, disk_node, "@device");
            if (buf.ptr) { out->disks[i].device = DISK_DEVICE_CODE(buf.ptr, buf.len); }
            buf = xpath_get_view(xml_ctx, disk_node, "@type");
            if (buf.ptr) { out->disks[i].type = DISK_TYPE_CODE(buf.ptr, buf.len); }
            buf = xpath_get_view(xml_ctx, disk_node, "target/@bus");
            if (buf.ptr) { out->disks[i].bus = DISK_BUS_CODE(buf.ptr, buf.len); }
            buf = xpath_get_view(xml_ctx, disk_node, "driver/@type");
            if (buf.ptr) { out->disks[i].fmt = DISK_FORMAT_CODE(buf.ptr, buf.len); }
            out->disks[i].dev = xpath_get_view(xml_ctx, disk_node, "target/@dev");
            out->disks[i].vol = xpath_get_view(xml_ctx, disk_node, "source/@file | source/@dev | source/@name");
            out->disks[i].xml = dump_node_xml(disk_node);
            str_view_t d = out->disks[i].dev;
            if (d.ptr[0] && d.ptr[1] && d.ptr[2] >= 'a' && d.ptr[2] <= 'z' && d.ptr[3] == '\0') {
                uint32_t bit = 1U << (d.ptr[2] - 'a');
                if (d.ptr[0] == 'v' && d.ptr[1] == 'd') vd_mask |= bit;
                else if (d.ptr[0] == 'h' && d.ptr[1] == 'd') hd_mask |= bit;
                else if (d.ptr[0] == 's' && d.ptr[1] == 'd') sd_mask |= bit;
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
            buf = xpath_get_view(xml_ctx, net_node, "@type");
            if (buf.ptr) { out->nets[i].type = NET_TYPE_CODE(buf.ptr, buf.len); }
            buf = xpath_get_view(xml_ctx, net_node, "model/@type");
            if (buf.ptr) { out->nets[i].model = NET_MODEL_CODE(buf.ptr, buf.len); }
            out->nets[i].dev = xpath_get_view(xml_ctx, net_node, "target/@dev");
            out->nets[i].mac = xpath_get_view(xml_ctx, net_node, "mac/@address");
            out->nets[i].xml = dump_node_xml(net_node);
        }
    }
    if (nets_obj) { xmlXPathFreeObject(nets_obj); }
    xmlXPathFreeContext(xml_ctx);
    return true;
}
