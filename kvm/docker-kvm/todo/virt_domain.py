#!/usr/bin/env -S python3 -B
# -*- coding: utf-8 -*-

import ctypes, sys, json, contextlib, datetime

VIR_UUID_STRING_BUFLEN = 37
MAX_DISKS       = 16
MAX_NETS        = 4
DISK_DEV_LEN    = 4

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
        ("virt_conn", ctypes.c_void_p),
        ("domain",    ctypes.c_void_p),
        ("uuid",      ctypes.c_char * VIR_UUID_STRING_BUFLEN),
    ]
    @property
    def uuid_str(self) -> str:
        return self.uuid.decode("utf-8", errors="replace")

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
    ]

class DiskInfo(ctypes.Structure):
    _fields_ = [
        ("device", ctypes.c_uint8),
        ("type",   ctypes.c_uint8),
        ("bus",    ctypes.c_uint8),
        ("dev",    StrView),
        ("vol",    StrView),
        ("xml",    StrView),
    ]

class NetInfo(ctypes.Structure):
    _fields_ = [
        ("type",  ctypes.c_uint8),
        ("model", ctypes.c_uint8),
        ("dev",   StrView),
        ("mac",   StrView),
        ("xml",   StrView),
    ]

def ctypes_to_python(val, field_type=None):
    if isinstance(val, StrView):
        if not val.ptr or val.len == 0:
            return ""
        return ctypes.string_at(val.ptr, val.len).decode("utf-8", errors="replace")
    # 1. Nested ctypes.Structure -> dict
    if isinstance(val, ctypes.Structure):
        return {name: ctypes_to_python(getattr(val, name), ftype) for name, ftype in val._fields_}
    # 2. ctypes.Array (excluding char arrays, which ctypes already turns into bytes)
    if isinstance(val, ctypes.Array):
        return [ctypes_to_python(item) for item in val]
    # 3. Byte strings (from c_char arrays) -> str
    if isinstance(val, bytes):
        return val.decode("utf-8", errors="replace")
    # 4. Raw c_void_p string pointers -> str | None
    if field_type is ctypes.c_void_p:
        return (ctypes.cast(val, ctypes.c_char_p).value.decode("utf-8") if val else None)
    # 5. Standard primitives (int, float, bool, None)
    return val

class DomainT(ctypes.Structure):
    _fields_ = [
        ("xml_doc",     ctypes.c_void_p),  # xmlDocPtr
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
        # Replace 'disks' and 'disk_count' with your actual field names
        if "disks" in data and "disk_count" in data:
            data["disks"] = data["disks"][: data["disk_count"]]
        if "nets" in data and "net_count" in data:
            data["nets"] = data["nets"][: data["net_count"]]
        return data

# Load shared library and bind signatures
lib = ctypes.CDLL("./libvirt_domain.so")
lib.get_domain_info.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.POINTER(DomainT)]
lib.get_domain_info.restype  = ctypes.c_int
lib.init_virt.argtypes = []
lib.init_virt.restype = ctypes.c_bool
lib.guest_is_runningargtypes = [ ctypes.POINTER(VirtCtx) ]
lib.guest_is_running.restype = ctypes.c_bool
lib.virt_ctx_cleanup.argtypes = [ctypes.POINTER(VirtCtx)]
lib.virt_ctx_cleanup.restype = None
lib.virt_ctx_init.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p, ctypes.c_char_p ]
lib.virt_ctx_init.restype = ctypes.c_bool
lib.virt_attach.argtypes = [ ctypes.POINTER(VirtCtx), ctypes.c_char_p ]
lib.virt_attach.restype = ctypes.c_bool
lib.refresh_all_pool.argtypes = [ ctypes.POINTER(VirtCtx) ]
lib.refresh_all_pool.restype = None

@contextlib.contextmanager
def virt_session(uri: str, uuid: str | None = None):
    ctx = VirtCtx()
    c_uri  = uri.encode('utf-8') if uri is not None else None
    c_uuid = uuid.encode('utf-8') if uuid is not None else None
    if not lib.virt_ctx_init(ctypes.byref(ctx), c_uri, c_uuid):
        raise RuntimeError(f'virt_ctx_init failed (uri={uri!r}, uuid={uuid!r})')
    try:
        yield ctx
    finally:
        lib.virt_ctx_cleanup(ctypes.byref(ctx))

def main():
    lib.init_virt()
    print(f'=======DomainT Len = {ctypes.sizeof(DomainT)}')
    uuid="8f29253e-a475-448a-9856-fa69606d45ba"
    uri="qemu+ssh://root@192.168.169.1:60022/system"
    out = DomainT()
    with virt_session(uri, uuid) as ctx:
        if lib.get_domain_info(ctypes.byref(ctx), ctypes.byref(out)) != 0:
            print("Failed to get domain info")
            sys.exit(1)
        print(json.dumps(out.to_dict(), indent=2))
        print(datetime.datetime.fromtimestamp(out.meta.vm_create).strftime("%Y-%m-%d %H:%M:%S"))

if __name__ == "__main__":
    main()

