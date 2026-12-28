#include "virt_oper.h"
#include "const.h"
#include <stdio.h>
#include <time.h>
//gcc -xc test.cc  const.c -Wl,-rpath,./ -L./ -lvirt_domain
void print_str(const char *key, str_view_t str) {
    printf("%s    : %.*s\n", key, str.len, str.ptr);
}
void print_domain_info(const struct domain_t *d) {
    if (!d) return;
    printf("=== Domain Info ===\n");
    print_str("UUID", d->uuid);
    printf("State   : %u (%s)\n", d->state, VM_STATE_STR(d->state));
    print_str("Desc", d->desc);
    printf("vCPUs   : %u / %u\n", d->curcpu, d->maxcpu);
    printf("Memory  : %u / %u KiB\n", d->curmem, d->maxmem);
    if (d->graphics.type != E_GFX_TYPE_NA) {
        printf("Graphic : %s %.*s:%d\n", GFX_TYPE_STR(d->graphics.type), d->graphics.listen.len, d->graphics.listen.ptr, d->graphics.port);
    }
    char buf[20];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", localtime(&d->meta.vm_create));
    print_str("meta ip", d->meta.vm_ipaddr);
    print_str("meta gw", d->meta.vm_gateway);
    print_str("meta creater", d->meta.vm_creater);
    printf("meta create :%s\n", buf);
    printf("last    : virtio=%s, ide=%s, sata=%s\n", d->last_virtio, d->last_ide, d->last_sata);
    printf("\n--- Disks ---\n");
    for (int i = 0; i < d->disk_count; i++) {
        printf("[%d] device=%s type=%s bus=%s dev=%.*s vol=%.*s\n", i,
               DISK_DEVICE_STR(d->disks[i].device),
               DISK_TYPE_STR(d->disks[i].type),
               DISK_BUS_STR(d->disks[i].bus),
               d->disks[i].dev.len, d->disks[i].dev.ptr,
               d->disks[i].vol.len, d->disks[i].vol.ptr);
        if (d->disks[i].xml.ptr) {
            printf("    XML:\n%.*s\n", d->disks[i].xml.len, d->disks[i].xml.ptr);
        }
    }
    printf("\n--- Network Interfaces ---\n");
    for (int i = 0; i < d->net_count; i++) {
        printf("[%d] type=%s dev=%s model=%.*s mac=%.*s\n", i,
               NET_TYPE_STR(d->nets[i].type),
               NET_MODEL_STR(d->nets[i].model),
               d->nets[i].dev.len, d->nets[i].dev.ptr,
               d->nets[i].mac.len, d->nets[i].mac.ptr);
        if (d->nets[i].xml.ptr) {
            printf("    XML:\n%.*s\n", d->nets[i].xml.len, d->nets[i].xml.ptr);
        }
    }
}
int main(int argc, char *argv[]) {
    (void)argc;(void)argv;
    fprintf(stderr, "domain_t len = %d\n", (int)sizeof(struct domain_t));
    if (argc != 2) { fprintf(stderr, "%s <uuid>\n", argv[0]); return -1; }
    const char *uuid=argv[1];
    const char *uri="qemu+ssh://root@192.168.169.1:60022/system";
    struct virt_ctx ctx;
    struct domain_t out = {};
    init_virt();
    if (!virt_ctx_init(&ctx, uri, uuid)) { return -1; }
    // int ret_val = get_domain_info(&ctx, &out);
    const char *new_uuid = "67ece265-1c95-4792-a179-0d4869636df7";
    int ret_val = virt_clone(&ctx, new_uuid);
    fprintf(stderr, "ret=%d\n", ret_val);
    //print_domain_info(&out);
    virt_ctx_cleanup(&ctx);
}
