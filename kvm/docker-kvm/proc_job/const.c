#include "utils.h"
#include "const.h"
#define _ITEM(n, c)   [c] = #n,
const char *disk_device_map[] = { S_D_DEVICE(_ITEM) };
const size_t disk_device_map_len = ARRAY_LEN(disk_device_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char  *disk_type_map[] = { S_D_TYPE(_ITEM) };
const size_t disk_type_map_len = ARRAY_LEN(disk_type_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char  *disk_bus_map[] = { S_D_BUS(_ITEM) };
const size_t disk_bus_map_len = ARRAY_LEN(disk_bus_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char *net_type_map[] = { S_N_TYPE(_ITEM) };
const size_t net_type_map_len = ARRAY_LEN(net_type_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char  *disk_format_map[] = { S_DISK_FORMAT(_ITEM) };
const size_t disk_format_map_len = ARRAY_LEN(disk_format_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char *net_model_map[] = { S_N_MODEL(_ITEM) };
const size_t net_model_map_len = ARRAY_LEN(net_model_map);
#undef _ITEM
#define _ITEM(n, c)   [c] = #n,
const char  *gfx_type_map[] = { S_GFX_TYPE(_ITEM) };
const size_t gfx_type_map_len = ARRAY_LEN(gfx_type_map);
#undef _ITEM
#define _ITEM(n, c)   [VIR_DOMAIN_##c] = #n,
const char *vm_state_map[] = { S_VM_STATE(_ITEM) };
const size_t vm_state_map_len = ARRAY_LEN(vm_state_map);
#undef _ITEM
