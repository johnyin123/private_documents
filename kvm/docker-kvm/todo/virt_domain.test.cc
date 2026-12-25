#include "virt_oper.h"
#include "virt_domain.h"
#include "const.h"
#include <stdio.h>
#include <time.h>
//gcc -xc test.cc  const.c -Wl,-rpath,./ -L./ -lvirt_domain
void print_domain_info(const struct domain_t *d) {
    if (!d) return;
    printf("=== Domain Info ===\n");
    printf("UUID    : %s\n", d->uuid);
    printf("State   : %u (%s)\n", d->state, VM_STATE_STR(d->state));
    printf("Desc    : %s\n", d->desc[0] ? d->desc : "(none)");
    printf("vCPUs   : %u / %u\n", d->curcpu, d->maxcpu);
    printf("Memory  : %u / %u KiB\n", d->curmem, d->maxmem);
    if (d->graphics.type != E_GFX_TYPE_NA) {
        printf("Graphic : %s %s:%d\n", GFX_TYPE_STR(d->graphics.type), d->graphics.listen, d->graphics.port);
    }
    char buf[20];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", localtime(&d->meta.vm_create));
    printf("meta    : %s, %s, %s, %s\n", d->meta.vm_ipaddr, d->meta.vm_gateway, d->meta.vm_creater, buf);
    printf("last    : virtio=%s, ide=%s, sata=%s\n", d->last_virtio, d->last_ide, d->last_sata);
    printf("\n--- Disks ---\n");
    for (int i = 0; i < d->disk_count; i++) {
        printf("[%d] device=%s type=%s bus=%s dev=%s vol=%s\n", i,
               DISK_DEVICE_STR(d->disks[i].device),
               DISK_TYPE_STR(d->disks[i].type),
               DISK_BUS_STR(d->disks[i].bus),
               d->disks[i].dev,
               d->disks[i].vol[0] ? d->disks[i].vol : "(empty)");
        if (d->disks[i].xml[0] != '\0') {
            printf("    XML:\n%s\n", d->disks[i].xml);
        }
    }
    printf("\n--- Network Interfaces ---\n");
    for (int i = 0; i < d->net_count; i++) {
        printf("[%d] type=%s dev=%s model=%s mac=%s\n", i,
               NET_TYPE_STR(d->nets[i].type),
               NET_MODEL_STR(d->nets[i].model),
               d->nets[i].dev[0] ? d->nets[i].dev : "(offline)",
               d->nets[i].mac);
        if (d->nets[i].xml[0] != '\0') {
            printf("    XML:\n%s\n", d->nets[i].xml);
        }
    }
}
int main(int argc, char *argv[]) {
    (void)argc;(void)argv;
    fprintf(stderr, "domain_t len = %d\n", (int)sizeof(struct domain_t));
    const char *uuid="8f29253e-a475-448a-9856-fa69606d45ba";
    const char *uri="qemu+ssh://root@192.168.169.1:60022/system";
    struct virt_ctx ctx;
    struct domain_t out = {};
    init_virt();
    if (!virt_ctx_init(&ctx, uri, uuid)) { return -1; }
    int ret_val = get_domain_info(&ctx, &out);
    virt_ctx_cleanup(&ctx);
    fprintf(stderr, "ret=%d\n", ret_val);
    print_domain_info(&out);
}
