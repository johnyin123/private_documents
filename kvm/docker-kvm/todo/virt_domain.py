#!/usr/bin/env -S python3 -B
# -*- coding: utf-8 -*-

import ctypes, sys, json

VIR_UUID_STRING_BUFLEN = 37
MAX_DISKS       = 32
MAX_NETS        = 4
DESC_LEN        = 256
DISK_DEVICE_LEN = 16
DISK_TYPE_LEN   = 16
DISK_BUS_LEN    = 16
DISK_DEV_LEN    = 4
DISK_VOL_LEN    = 256
NET_TYPE_LEN    = 16
NET_DEV_LEN     = 16
NET_MODEL_LEN   = 16
NET_MAC_LEN     = 24
DEV_XML_LEN     = 1024

class DiskInfo(ctypes.Structure):
    _fields_ = [
        ("device", ctypes.c_char * DISK_DEVICE_LEN),
        ("type",   ctypes.c_char * DISK_TYPE_LEN),
        ("bus",    ctypes.c_char * DISK_BUS_LEN),
        ("dev",    ctypes.c_char * DISK_DEV_LEN),
        ("vol",    ctypes.c_char * DISK_VOL_LEN),
        ("xml",    ctypes.c_char * DEV_XML_LEN),
    ]

class NetInfo(ctypes.Structure):
    _fields_ = [
        ("type",  ctypes.c_char * NET_TYPE_LEN),
        ("dev",   ctypes.c_char * NET_DEV_LEN),
        ("model", ctypes.c_char * NET_MODEL_LEN),
        ("mac",   ctypes.c_char * NET_MAC_LEN),
        ("xml",   ctypes.c_char * DEV_XML_LEN),
    ]

def ctypes_to_python(val, field_type=None):
    # 1. Nested ctypes.Structure -> dict
    if isinstance(val, ctypes.Structure):
        return {
            name: ctypes_to_python(getattr(val, name), ftype)
            for name, ftype in val._fields_
        }

    # 2. ctypes.Array (excluding char arrays, which ctypes already turns into bytes)
    if isinstance(val, ctypes.Array):
        return [ctypes_to_python(item) for item in val]

    # 3. Byte strings (from c_char arrays) -> str
    if isinstance(val, bytes):
        return val.decode("utf-8", errors="replace")

    # 4. Raw c_void_p string pointers -> str | None
    if field_type is ctypes.c_void_p:
        return (
            ctypes.cast(val, ctypes.c_char_p).value.decode("utf-8")
            if val
            else None
        )

    # 5. Standard primitives (int, float, bool, None)
    return val

class DomainT(ctypes.Structure):
    _fields_ = [
        ("uuid",        ctypes.c_char * VIR_UUID_STRING_BUFLEN),
        ("state",       ctypes.c_uint8),
        ("desc",        ctypes.c_char * DESC_LEN),
        ("curcpu",      ctypes.c_uint32),
        ("maxcpu",      ctypes.c_uint32),
        ("curmem",      ctypes.c_uint32),
        ("maxmem",      ctypes.c_uint32),
        ("cputime",     ctypes.c_uint64),
        ("last_virtio", ctypes.c_char * 4),
        ("last_ide",    ctypes.c_char * 4),
        ("last_sata",   ctypes.c_char * 4),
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
lib.libvirt_domain.argtypes = [ ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(DomainT)]
lib.libvirt_domain.restype  = ctypes.c_int

def main():
    uuid="8f29253e-a475-448a-9856-fa69606d45ba"
    uri="qemu+ssh://root@192.168.169.1:60022/system"
    out = DomainT()
    if lib.libvirt_domain(uri.encode("utf-8"), uuid.encode("utf-8"), ctypes.byref(out)) != 0:
        print("Failed to get domain info")
        sys.exit(1)
    print(json.dumps(out.to_dict(), indent=2))

if __name__ == "__main__":
    main()

