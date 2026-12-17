#ifndef __VIRT_OPER_H_081158_65995126__INC__
#define __VIRT_OPER_H_081158_65995126__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <stdbool.h>
struct virt_ctx {
    virConnectPtr virt_conn;
    virDomainPtr domain;
    char uuid[VIR_UUID_STRING_BUFLEN];
};
bool init_virt();
bool guest_is_running(struct virt_ctx *ctx);
void virt_ctx_cleanup(struct virt_ctx *ctx);
bool virt_ctx_init(struct virt_ctx *ctx, const char *uri, const char *uuid);
bool virt_attach(struct virt_ctx *ctx, const char *xml);

#ifdef __cplusplus
}
#endif
#endif
