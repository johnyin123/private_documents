# -*- coding: utf-8 -*-

import logging, ctypes, typing, types
logger = logging.getLogger(__name__)

MAX_SNAPSHOT           : typing.Final[int] =  16
MAX_DISKS              : typing.Final[int] =  16
MAX_NETS               : typing.Final[int] =  4
DISK_DEV_LEN           : typing.Final[int] =  4
NODE_MODEL_LEN         : typing.Final[int] =  32
HOST_NAME_MAX          : typing.Final[int] =  64
VIR_UUID_STRING_BUFLEN : typing.Final[int] =  37
#const.h disk_device_t
D_DEV_DISK   : typing.Final[int] = 1
D_DEV_CDROM  : typing.Final[int] = 2
D_DEV_FLOPPY : typing.Final[int] = 3
#const.h gfx_type_t
E_GFX_TYPE_VNC  : typing.Final[int] = 1
E_GFX_TYPE_SPICE: typing.Final[int] = 2

def ctypes_to_python(val, field_type=None):
    if isinstance(val, StrView):
        if not val.ptr or val.len == 0:
            return ""
        return ctypes.string_at(val.ptr, val.len).decode("utf-8", errors="replace")
    if isinstance(val, ctypes.Structure):
        return {name: ctypes_to_python(getattr(val, name), ftype) for name, ftype in val._fields_}
    if isinstance(val, ctypes.Array):
        return [ctypes_to_python(item) for item in val]
    if isinstance(val, bytes):
        return val.decode("utf-8", errors="replace")
    if field_type is ctypes.c_void_p:
        return (ctypes.cast(val, ctypes.c_char_p).value.decode("utf-8") if val else None)
    return val

class StrView(ctypes.Structure):
    _fields_ = [
        ("ptr", ctypes.c_void_p),  # Use c_void_p so ctypes doesn't stop early or copy
        ("len", ctypes.c_size_t),
    ]
    def to_str(self) -> str:
        if not self.ptr or self.len == 0:
            return ""
        return ctypes.string_at(self.ptr, self.len).decode("utf-8", errors="replace")

class VirtCtx(ctypes.Structure):
    _fields_ = [
        ("conn",           ctypes.c_void_p),
        ("domain",         ctypes.c_void_p),
        ("xml_doc",        ctypes.c_void_p),
        ("snapshot_count", ctypes.c_int),
        ("snapshot_names", ctypes.c_char_p * MAX_SNAPSHOT),
    ]

class NodeInfo(ctypes.Structure):
    _fields_ = [
        ("model",    ctypes.c_char * NODE_MODEL_LEN),
        ("memory",   ctypes.c_ulong),
        ("cpus",     ctypes.c_uint),
        ("mhz",      ctypes.c_uint),
        ("nodes",    ctypes.c_uint),
        ("sockets",  ctypes.c_uint),
        ("cores",    ctypes.c_uint),
        ("threads",  ctypes.c_uint),
        ("hostname", ctypes.c_char * HOST_NAME_MAX),
        ("active",   ctypes.c_int),
        ("totalvm",  ctypes.c_int),
        ("freemem",  ctypes.c_uint32),
    ]
    def to_dict(self) -> dict:
        return ctypes_to_python(self)

class MetaInfo(ctypes.Structure):
    _fields_ = [
        ("vm_ipaddr",  StrView),
        ("vm_gateway", StrView),
        ("vm_create",  ctypes.c_int64),
        ("vm_creater", StrView),
    ]

class GraphicInfo(ctypes.Structure):
    _fields_ = [
        ("type",   ctypes.c_uint8),
        ("port",   ctypes.c_uint16),
        ("listen", StrView),
        ("passwd", StrView),
    ]

class DiskInfo(ctypes.Structure):
    _fields_ = [
        ("device",        ctypes.c_uint8),
        ("type",          ctypes.c_uint8),
        ("bus",           ctypes.c_uint8),
        ("fmt",           ctypes.c_uint8),
        ("capacity_mb",   ctypes.c_uint32),
        ("allocation_mb", ctypes.c_uint32),
        ("physical_mb",   ctypes.c_uint32),
        ("dev",           StrView),
        ("vol",           StrView),
        ("xml",           StrView),
    ]

class NetInfo(ctypes.Structure):
    _fields_ = [
        ("type",  ctypes.c_uint8),
        ("model", ctypes.c_uint8),
        ("dev",   StrView),
        ("mac",   StrView),
        ("xml",   StrView),
    ]

class DomainT(ctypes.Structure):
    _fields_ = [
        ("uuid",        StrView),
        ("desc",        StrView),
        ("state",       ctypes.c_uint8),
        ("curcpu",      ctypes.c_uint16),
        ("maxcpu",      ctypes.c_uint16),
        ("curmem",      ctypes.c_uint32),
        ("maxmem",      ctypes.c_uint32),
        ("last_virtio", ctypes.c_char * DISK_DEV_LEN),
        ("last_ide",    ctypes.c_char * DISK_DEV_LEN),
        ("last_sata",   ctypes.c_char * DISK_DEV_LEN),
        ("meta",        MetaInfo),
        ("graphics",    GraphicInfo),
        ("disk_count",  ctypes.c_uint8),
        ("disks",       DiskInfo * MAX_DISKS),
        ("net_count",   ctypes.c_uint8),
        ("nets",        NetInfo * MAX_NETS),
    ]
    def to_dict(self) -> dict:
        data = ctypes_to_python(self)
        # data.pop('xml_doc', None)
        # Replace 'disks' and 'disk_count' with your actual field names
        if "disks" in data and "disk_count" in data:
            data["disks"] = data["disks"][: data["disk_count"]]
        if "nets" in data and "net_count" in data:
            data["nets"] = data["nets"][: data["net_count"]]
        return data

class uuid_list(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_char * VIR_UUID_STRING_BUFLEN)]

# Load shared library and bind signatures
_lib = ctypes.CDLL("./libvirt_domain.so")
_lib.init_virt.argtypes = []
_lib.init_virt.restype = ctypes.c_bool
_lib.virt_ctx_init.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p, ctypes.c_char_p ]
_lib.virt_ctx_init.restype = ctypes.c_bool
_lib.virt_node_info.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(NodeInfo) ]
_lib.virt_node_info.restype = ctypes.c_bool
_lib.virt_ctx_cleanup.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_ctx_cleanup.restype = None
_lib.virt_domxml.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p, ctypes.c_size_t ]
_lib.virt_domxml.restype = ctypes.c_bool
_lib.virt_start.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_start.restype = ctypes.c_bool
_lib.virt_stop.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_stop.restype = ctypes.c_bool
_lib.virt_poweroff.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_poweroff.restype = ctypes.c_bool
_lib.virt_reset.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_reset.restype = ctypes.c_bool
_lib.virt_define.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_define.restype = ctypes.c_bool
_lib.virt_destroy.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.virt_destroy.restype = ctypes.c_bool
_lib.virt_attach.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_attach.restype = ctypes.c_bool
_lib.virt_detach.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_detach.restype = ctypes.c_bool
_lib.virt_clone.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_clone.restype  = ctypes.c_bool
_lib.virt_migrate.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(VirtCtx) ]
_lib.virt_migrate.restype  = ctypes.c_bool
_lib.get_domain_info.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(DomainT), ctypes.c_char_p ]
_lib.get_domain_info.restype  = ctypes.c_bool
_lib.virt_snapshot_add.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_snapshot_add.restype  = ctypes.c_bool
_lib.virt_snapshot_del.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_snapshot_del.restype  = ctypes.c_bool
_lib.virt_snapshot_revert.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_snapshot_revert.restype  = ctypes.c_bool
_lib.virt_snapshot_list.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(ctypes.POINTER(ctypes.c_char_p)), ctypes.POINTER(ctypes.c_int) ]
_lib.virt_snapshot_list.restype = ctypes.c_bool
_lib.virt_snapshot_curr.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p, ctypes.c_size_t ]
_lib.virt_snapshot_curr.restype  = ctypes.c_bool
_lib.virt_vol_del.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_vol_del.restype  = ctypes.c_bool
_lib.guest_is_runningargtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.guest_is_running.restype = ctypes.c_bool
_lib.refresh_all_pool.argtypes = [ ctypes.POINTER(VirtCtx) ]
_lib.refresh_all_pool.restype = None
_lib.virt_setcpu.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_uint ]
_lib.virt_setcpu.restype  = ctypes.c_bool
_lib.virt_setmem.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_uint ] #MiB
_lib.virt_setmem.restype  = ctypes.c_bool
_lib.virt_setdesc.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_setdesc.restype  = ctypes.c_bool
_lib.virt_setmeta.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
_lib.virt_setmeta.restype  = ctypes.c_bool
_lib.virt_strerror.argtypes = []
_lib.virt_strerror.restype = ctypes.c_char_p
_lib.list_all_domains.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(uuid_list), ctypes.c_size_t ]
_lib.list_all_domains.restype = ctypes.c_int

def virt_strerror()->str:
    raw_err = _lib.virt_strerror()
    return raw_err.decode("utf-8", errors="replace") if raw_err else ""

class VirtError(RuntimeError):
    pass

class VirtContext:
    def __init__(self, uri: str, uuid: str | None = None) -> None:
        self._ctx = VirtCtx()
        self._ptr = ctypes.byref(self._ctx)
        self._closed = False
        if not _lib.virt_ctx_init(self._ptr, uri.encode("utf-8"), uuid.encode("utf-8") if uuid is not None else None):
            raise VirtError(f'Failed to initialize VirtCtx {virt_strerror()}')

    def close(self) -> None:
        if not self._closed:
            _lib.virt_ctx_cleanup(self._ptr)
            self._closed = True

    def __enter__(self) -> "VirtContext":
        return self

    def __exit__(self, exc_type: type[BaseException] | None, exc_val: BaseException | None, exc_tb: types.TracebackType | None,) -> None:
        self.close()

    def __del__(self) -> None:
        self.close()

    def domxml(self) -> str:
        buf_len = 16*1024
        xml_buf = ctypes.create_string_buffer(buf_len)
        if not _lib.virt_domxml(self._ptr, xml_buf, buf_len):
            raise VirtError(f'domxml {virt_strerror()}')
        return xml_buf.value.decode("utf-8")

    def define(self, xml: str) -> None:
        if not _lib.virt_define(self._ptr, xml.encode("utf-8")):
            raise VirtError(f'Failed define {virt_strerror()}')

    def start(self) -> None:
        if not _lib.virt_start(self._ptr):
            raise VirtError(f'Failed star {virt_strerror()}')

    def stop(self) -> None:
        if not _lib.virt_stop(self._ptr):
            raise VirtError(f'Failed stop {virt_strerror()}')

    def poweroff(self) -> None:
        if not _lib.virt_poweroff(self._ptr):
            raise VirtError(f'Failed poweroff {virt_strerror()}')

    def reset(self) -> None:
        if not _lib.virt_reset(self._ptr):
            raise VirtError(f'Failed reset {virt_strerror()}')

    def destroy(self) -> None:
        if not _lib.virt_destroy(self._ptr):
            raise VirtError(f'Failed destroy {virt_strerror()}')

    def attach(self, xml: str) -> None:
        if not _lib.virt_attach(self._ptr, xml.encode("utf-8")):
            raise VirtError(f'Failed attach {virt_strerror()}')

    def detach(self, xml: str) -> None:
        if not _lib.virt_detach(self._ptr, xml.encode("utf-8")):
            raise VirtError(f'Failed detach {virt_strerror()}')

    def clone(self, new_uuid: str) -> None:
        if not _lib.virt_clone(self._ptr, new_uuid.encode("utf-8")):
            raise VirtError(f'Failed clone {new_uuid} {virt_strerror()}')

    def migrate_to(self, dest: "VirtContext") -> None:
        if not _lib.virt_migrate(self._ptr, dest._ptr):
            raise VirtError(f'Migration failed {virt_strerror()}')

    def get_node_info(self) -> dict:
        info = NodeInfo()
        if not _lib.virt_node_info(self._ptr,ctypes.byref(info)):
            raise VirtError(f'Failed get node info {virt_strerror()}')
        return info.to_dict()

    def get_domain_info(self, uuid: str | None = None) -> dict:
        info = DomainT()
        if not _lib.get_domain_info(self._ptr, ctypes.byref(info), uuid.encode("utf-8") if uuid is not None else None):
            raise VirtError(f'Failed get domain info {virt_strerror()}')
        return info.to_dict()

    def delete_vol(self, path: str) -> None:
        if not _lib.virt_vol_del(self._ptr, path.encode("utf-8")):
            raise VirtError(f'delte vol failed {virt_strerror()}')

    def refresh_all_pool(self) -> None:
        _lib.refresh_all_pool(self._ptr)

    def is_running(self) -> bool:
        return bool(_lib.guest_is_running(self._ptr))

    def setcpu(self, vcpu:int) -> None:
        if not _lib.virt_setcpu(self._ptr, vcpu):
            raise VirtError(f'setcpu failed {virt_strerror()}')

    def setmem(self, mem_mb:int) -> None:
        if not _lib.virt_setmem(self._ptr, mem_mb):
            raise VirtError(f'setmem failed {virt_strerror()}')

    def setdesc(self, desc:str) -> None:
        if not _lib.virt_setdesc(self._ptr, desc.encode("utf-8")):
            raise VirtError(f'setdesc failed {virt_strerror()}')

    def setmeta(self, xml:str) -> None:
        if not _lib.virt_setmeta(self._ptr, xml.encode("utf-8")):
            raise VirtError(f'setmeta failed {virt_strerror()}')

    def snapshot_add(self, name:str) -> None:
        if not _lib.virt_snapshot_add(self._ptr, name.encode("utf-8")):
            raise VirtError(f'snapshot add failed {virt_strerror()}')

    def snapshot_del(self, name:str) -> None:
        if not _lib.virt_snapshot_del(self._ptr, name.encode("utf-8")):
            raise VirtError(f'snapshot del failed {virt_strerror()}')

    def snapshot_revert(self, name:str) -> None:
        if not _lib.virt_snapshot_revert(self._ptr, name.encode("utf-8")):
            raise VirtError(f'snapshot revert failed {virt_strerror()}')

    def get_snapshot_names(self) -> list[str]:
        names_ptr = ctypes.POINTER(ctypes.c_char_p)()
        count = ctypes.c_int(0)
        if not _lib.virt_snapshot_list(self._ptr, ctypes.byref(names_ptr), ctypes.byref(count)):
            raise VirtError(f'snapshot list {virt_strerror()}')
        return [names_ptr[i].decode("utf-8") for i in range(count.value)]

    def snapshot_current(self) -> str | None:
        buf = ctypes.create_string_buffer(128)
        if not _lib.virt_snapshot_curr(self._ptr, buf, len(buf)):
            return None
        return buf.value.decode("utf-8")

    def all_vm_uuids(self, capacity: int = 64) -> list[str]:
        out_list = (uuid_list * capacity)()
        count = _lib.list_all_domains(self._ptr, out_list, capacity)
        if count < 0:
            raise VirtError(f'all_vm_uuids {virt_strerror()}')
        return [out_list[i].uuid.decode("utf-8") for i in range(count)]
