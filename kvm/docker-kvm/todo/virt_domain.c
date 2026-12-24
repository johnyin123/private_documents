#define G_ENV_DEF
#include "global.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libvirt/libvirt.h>
#include <libxml/parser.h>
#include <libxml/xpath.h>
#include <libxml/xmlsave.h>
#include "virt_oper.h"
#include "virt_domain.h"
/* --- Stack-writer context for serializing a node directly into char[DEV_XML_LEN] --- */
typedef struct { char *buf; size_t cap; size_t len; } stack_writer_t;
static int stack_write_cb(void *context, const char *buffer, int len) {
    stack_writer_t *w = (stack_writer_t *)context;
    if (!w || len < 0) return -1;
    if (w->len + 1 < w->cap) {
        size_t avail = w->cap - 1 - w->len;
        size_t to_copy = ((size_t)len < avail) ? (size_t)len : avail;
        memcpy(w->buf + w->len, buffer, to_copy);
        w->len += to_copy;
        w->buf[w->len] = '\0';
    }
    return len; /* Report all bytes consumed so libxml2 doesn't error on truncation */
}
static void dump_node_xml(xmlNodePtr node, char *dst, size_t dst_size) {
    if (!node || !dst || dst_size == 0) return;
    dst[0] = '\0';
    stack_writer_t writer = { .buf = dst, .cap = dst_size, .len = 0 };
    xmlSaveCtxtPtr save = xmlSaveToIO(stack_write_cb, NULL, &writer, NULL, XML_SAVE_FORMAT);
    if (save) {
        xmlSaveTree(save, node);
        xmlSaveClose(save);
    }
}
/* --- Relative XPath helper (evaluates from ctx->node if non-NULL, or document root) --- */
static void xpath_copy_str(xmlXPathContextPtr ctx, xmlNodePtr base, const char *expr, char *dst, size_t dst_size) {
    if (!dst || dst_size == 0) { return; }
    dst[0] = '\0';
    ctx->node = base;
    xmlXPathObjectPtr obj = xmlXPathEvalExpression(BAD_CAST expr, ctx);
    if (obj && obj->nodesetval && obj->nodesetval->nodeNr > 0) {
        xmlNodePtr node = obj->nodesetval->nodeTab[0];
        if (node->children && node->children->content) {
            int n = STR_CPY(dst, dst_size, (const char *)node->children->content);
            if (n <= 0 || (size_t)n >= dst_size) { log_error("%s STR_CPY ERROR", expr); }
        }
    }
    if (obj) xmlXPathFreeObject(obj);
    ctx->node = NULL;
}
static uint32_t xpath_get_u32(xmlXPathContextPtr ctx, const char *expr, uint32_t fallback) {
    char buf[32];
    xpath_copy_str(ctx, NULL, expr, buf, sizeof(buf));
    return (buf[0] != '\0') ? (uint32_t)strtoul(buf, NULL, 10) : fallback;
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
int get_domain_info(struct virt_ctx *ctx, struct domain_t *out) {
    if (!ctx || !ctx->domain || !out) { return -1; }
    int ret_val = 0;
    memset(out, 0, sizeof(*out));
    virDomainInfo info;
    if (virDomainGetInfo(ctx->domain, &info) == 0) {
        out->state   = info.state;
        out->cputime = info.cpuTime;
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
    /* Domain-level fields */
    xpath_copy_str(xml_ctx, NULL, "/domain/uuid",        out->uuid, sizeof(out->uuid));
    xpath_copy_str(xml_ctx, NULL, "/domain/description", out->desc, sizeof(out->desc));
    out->maxcpu = xpath_get_u32(xml_ctx, "/domain/vcpu", out->curcpu);
    uint32_t xml_curcpu = xpath_get_u32(xml_ctx, "/domain/vcpu/@current", out->maxcpu);
    if (out->curcpu == 0) out->curcpu = xml_curcpu;
    uint32_t xml_maxmem = xpath_get_u32(xml_ctx, "/domain/memory", 0);
    uint32_t xml_curmem = xpath_get_u32(xml_ctx, "/domain/currentMemory", 0);
    if (xml_maxmem > 0) out->maxmem = xml_maxmem;
    if (xml_curmem > 0) out->curmem = xml_curmem;
    /* 1. Parse all <disk> elements */
    uint32_t vd_mask = 0, hd_mask = 0, sd_mask = 0;
    xmlXPathObjectPtr disks_obj = xmlXPathEvalExpression(BAD_CAST "//devices/disk", xml_ctx);
    if (disks_obj && disks_obj->nodesetval) {
        out->disk_count = disks_obj->nodesetval->nodeNr;
        if (out->disk_count > MAX_DISKS) out->disk_count = MAX_DISKS;
        for (int i = 0; i < out->disk_count; i++) {
            xmlNodePtr disk_node = disks_obj->nodesetval->nodeTab[i];
            xpath_copy_str(xml_ctx, disk_node, "@device",      out->disks[i].device, sizeof(out->disks[i].device));
            xpath_copy_str(xml_ctx, disk_node, "@type",        out->disks[i].type,   sizeof(out->disks[i].type));
            xpath_copy_str(xml_ctx, disk_node, "target/@bus",  out->disks[i].bus,    sizeof(out->disks[i].bus));
            xpath_copy_str(xml_ctx, disk_node, "target/@dev",  out->disks[i].dev,    sizeof(out->disks[i].dev));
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
            xpath_copy_str(xml_ctx, net_node, "@type",        out->nets[i].type,  sizeof(out->nets[i].type));
            xpath_copy_str(xml_ctx, net_node, "target/@dev",  out->nets[i].dev,   sizeof(out->nets[i].dev));
            xpath_copy_str(xml_ctx, net_node, "model/@type",  out->nets[i].model, sizeof(out->nets[i].model));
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
EXPORT_API int libvirt_domain(const char *uri, const char *uuid, struct domain_t *out) {
    struct virt_ctx ctx;
    if (!virt_ctx_init(&ctx, uri, uuid)) { return -1; }
    int ret_val = get_domain_info(&ctx, out);
    virt_ctx_cleanup(&ctx);
    return ret_val;
}
LIB_INIT static void Initializer() {
    const char* env_val = getenv("TRACE");
    if(env_val) g_env.trace_level = atoi(env_val);
    log_debug("Library initialized!\n");
    if (!init_virt()) { log_error("init_virt failed"); }
}
LIB_DEINIT static void Deinitializer() {
    log_debug("Library deinitialized!\n");
}
#if 0
static const char *domain_state_str(uint8_t state) {
    switch (state) {
        case VIR_DOMAIN_NOSTATE:     return "nostate";
        case VIR_DOMAIN_RUNNING:     return "running";
        case VIR_DOMAIN_BLOCKED:     return "blocked";
        case VIR_DOMAIN_PAUSED:      return "paused";
        case VIR_DOMAIN_SHUTDOWN:    return "shutdown";
        case VIR_DOMAIN_SHUTOFF:     return "shutoff";
        case VIR_DOMAIN_CRASHED:     return "crashed";
        case VIR_DOMAIN_PMSUSPENDED: return "pmsuspended";
        default:                     return "unknown";
    }
}
void print_domain_info(const struct domain_t *d) {
    if (!d) return;
    printf("=== Domain Info ===\n");
    printf("UUID    : %s\n", d->uuid);
    printf("State   : %u (%s)\n", d->state, domain_state_str(d->state));
    printf("Desc    : %s\n", d->desc[0] ? d->desc : "(none)");
    printf("vCPUs   : %u / %u\n", d->curcpu, d->maxcpu);
    printf("Memory  : %u / %u KiB\n", d->curmem, d->maxmem);
    printf("CPU Time: %llu ns\n", (unsigned long long)d->cputime);
    printf("last: virtio=%s, ide=%s, sata=%s\n", d->last_virtio, d->last_ide, d->last_sata);

    printf("\n--- Disks ---\n");
    for (int i = 0; i < MAX_DISKS; i++) {
        /* Stop when we hit an unpopulated slot */
        if (d->disks[i].device[0] == '\0' && d->disks[i].dev[0] == '\0') {
            break;
        }
        printf("[%d] device=%s type=%s bus=%s dev=%s vol=%s\n",
               i,
               d->disks[i].device,
               d->disks[i].type,
               d->disks[i].bus,
               d->disks[i].dev,
               d->disks[i].vol[0] ? d->disks[i].vol : "(empty)");
        if (d->disks[i].xml[0] != '\0') {
            printf("    XML:\n%s\n", d->disks[i].xml);
        }
    }

    printf("\n--- Network Interfaces ---\n");
    for (int i = 0; i < MAX_NETS; i++) {
        if (d->nets[i].type[0] == '\0' && d->nets[i].mac[0] == '\0') {
            break;
        }
        printf("[%d] type=%s dev=%s model=%s mac=%s\n",
               i,
               d->nets[i].type,
               d->nets[i].dev[0] ? d->nets[i].dev : "(offline)",
               d->nets[i].model[0] ? d->nets[i].model : "(default)",
               d->nets[i].mac);
        if (d->nets[i].xml[0] != '\0') {
            printf("    XML:\n%s\n", d->nets[i].xml);
        }
    }
}
int main(int argc, char *argv[]) {
    (void)argc;(void)argv;
    if (!init_virt()) { return 2; }
    fprintf(stderr, "domain_t len = %d\n", (int)sizeof(struct domain_t));
    const char *uuid="8f29253e-a475-448a-9856-fa69606d45ba";
    const char *uri="qemu+ssh://root@192.168.169.1:60022/system";
    struct virt_ctx ctx;
    if (!virt_ctx_init(&ctx, uri, uuid)) { return -2; }
    struct domain_t out = {};
    int ret_val = get_domain_info(&ctx, &out);
    virt_ctx_cleanup(&ctx);
    fprintf(stderr, "ret=%d\n", ret_val);
    print_domain_info(&out);
}
#endif
