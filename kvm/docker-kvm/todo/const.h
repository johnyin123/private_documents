#ifndef __CONST_H_081906_3361264423__INC__
#define __CONST_H_081906_3361264423__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <stddef.h>
#include <stdint.h>
#include <string.h>
static inline const void *code2ptr(const uint16_t code, const void *tbl[], const size_t tbl_len, const void *nodef) {
    if(code < tbl_len) { return tbl[code] ? tbl[code] : nodef; }
    return nodef;
}
static inline uint16_t str2code(const char *m, size_t len, const void *tbl[], const size_t tbl_len, uint16_t nodef) {
    for(size_t i = 0; i < tbl_len; i++) {
        const char *s = (const char *)tbl[i];
        if(s && strlen(s)==len && memcmp(m, s, len)==0) return (uint16_t)i;
    }
    return nodef;
}

#define S_D_DEVICE(X) \
    X(NA,     D_DEV_NA) \
    X(disk,   D_DEV_DISK) \
    X(cdrom,  D_DEV_CDROM) \
    X(floppy, D_DEV_FLOPPY)
extern const size_t disk_device_map_len;
extern const char  *disk_device_map[];
#define DISK_DEVICE_STR(c) (const char *)code2ptr((c), (const void **)disk_device_map, disk_device_map_len, "NONE")
#define DISK_DEVICE_CODE(s, len)  str2code((s), (len), (const void **)disk_device_map, disk_device_map_len, D_DEV_NA)
#define _ITEM(n, c)   c,
enum disk_device_t { S_D_DEVICE(_ITEM) };
#undef _ITEM

#define S_D_TYPE(X) \
    X(NA,      D_TYPE_NA) \
    X(file,    D_TYPE_FILE) \
    X(block,   D_TYPE_BLOCK) \
    X(dir,     D_TYPE_DIR) \
    X(network, D_TYPE_NETWORK) \
    X(volume,  D_TYPE_VOLUME)
extern const size_t disk_type_map_len;
extern const char  *disk_type_map[];
#define DISK_TYPE_STR(c) (const char *)code2ptr((c), (const void **)disk_type_map, disk_type_map_len, "NA")
#define DISK_TYPE_CODE(s, len)  str2code((s), (len), (const void **)disk_type_map, disk_type_map_len, D_TYPE_NA)
#define _ITEM(n, c)   c,
enum disk_type_t { S_D_TYPE(_ITEM) };
#undef _ITEM

#define S_D_BUS(X) \
    X(NA,     D_BUS_NA) \
    X(virtio, D_BUS_VIRTIO) \
    X(ide,    D_BUS_IDE) \
    X(sata,   D_BUS_SATA) \
    X(scsi,   D_BUS_SCSI)
extern const size_t disk_bus_map_len;
extern const char  *disk_bus_map[];
#define DISK_BUS_STR(c) (const char *)code2ptr((c), (const void **)disk_bus_map, disk_bus_map_len, "NA")
#define DISK_BUS_CODE(s, len)  str2code((s), (len), (const void **)disk_bus_map, disk_bus_map_len, D_BUS_NA)
#define _ITEM(n, c)   c,
enum disk_bus_t { S_D_BUS(_ITEM) };
#undef _ITEM

#define S_N_TYPE(X) \
    X(NA,      N_TYPE_NA) \
    X(network, N_TYPE_NETWORK) \
    X(bridge,  N_TYPE_BRIDGE)
extern const size_t net_type_map_len;
extern const char  *net_type_map[];
#define NET_TYPE_STR(c) (const char *)code2ptr((c), (const void **)net_type_map, net_type_map_len, "NA")
#define NET_TYPE_CODE(s, len)  str2code((s), (len), (const void **)net_type_map, net_type_map_len, N_TYPE_NA)
#define _ITEM(n, c)   c,
enum net_type_t { S_N_TYPE(_ITEM) };
#undef _ITEM

#define S_N_MODEL(X) \
    X(NA,       N_MODEL_NA) \
    X(virtio,   N_MODEL_VIRTIO) \
    X(e1000,    N_MODEL_E1000) \
    X(e1000e,   N_MODEL_E1000E) \
    X(rtl8139,  N_MODEL_RTL8139) \
    X(ne2k_pci, N_MODEL_NE2K_PCI) \
    X(pcnet,    N_MODEL_PCNET)
extern const size_t net_model_map_len;
extern const char  *net_model_map[];
#define NET_MODEL_STR(c) (const char *)code2ptr((c), (const void **)net_model_map, net_model_map_len, "NA")
#define NET_MODEL_CODE(s, len)  str2code((s), (len), (const void **)net_model_map, net_model_map_len, N_MODEL_NA)
#define _ITEM(n, c)   c,
enum net_model_t { S_N_MODEL(_ITEM) };
#undef _ITEM

#define S_GFX_TYPE(X) \
    X(NA,    E_GFX_TYPE_NA) \
    X(vnc,   E_GFX_TYPE_VNC) \
    X(spice, E_GFX_TYPE_SPICE)
extern const size_t gfx_type_map_len;
extern const char  *gfx_type_map[];
#define GFX_TYPE_STR(c) (const char *)code2ptr((c), (const void **)gfx_type_map, gfx_type_map_len, "NA")
#define GFX_TYPE_CODE(s, len)  str2code((s), (len), (const void **)gfx_type_map, gfx_type_map_len, E_GFX_TYPE_NA)
#define _ITEM(n, c)   c,
enum gfx_type_t { S_GFX_TYPE(_ITEM) };
#undef _ITEM

#include <libvirt/libvirt.h>
#define S_VM_STATE(X) \
    X(nostate,     VIR_DOMAIN_NOSTATE) \
    X(running,     VIR_DOMAIN_RUNNING) \
    X(blocked,     VIR_DOMAIN_BLOCKED) \
    X(paused,      VIR_DOMAIN_PAUSED) \
    X(shutdown,    VIR_DOMAIN_SHUTDOWN) \
    X(shutoff,     VIR_DOMAIN_SHUTOFF) \
    X(crashed,     VIR_DOMAIN_CRASHED) \
    X(pmsuspended, VIR_DOMAIN_PMSUSPENDED)

extern const size_t vm_state_map_len;
extern const char  *vm_state_map[];
#define VM_STATE_STR(c) (const char *)code2ptr((c), (const void **)vm_state_map, vm_state_map_len, "nostate")

#ifdef __cplusplus
}
#endif
#endif
