# -*- coding: utf-8 -*-
import os, uuid, datetime
from types import MappingProxyType
from typing import Final
# # env: DATA_DIR, TOKEN_DIR, META_SRV, CTRL_KEY
# # use etcd as persistent
ETCD_PREFIX      : Final[str | None] = os.environ.get('ETCD_PREFIX')
ETCD_SRV         : Final[str] = os.environ.get('ETCD_SRV', 'localhost')
ETCD_PORT        : Final[int] = int(os.environ.get('ETCD_PORT', 2379))
ETCD_CA          : Final[str | None] = os.environ.get('ETCD_CA')
ETCD_KEY         : Final[str | None] = os.environ.get('ETCD_KEY')
ETCD_CERT        : Final[str | None] = os.environ.get('ETCD_CERT')
DATA_DIR         : Final[str] = os.environ.get('DATA_DIR', '/dev/shm/simplekvm/work' if ETCD_PREFIX else os.path.join(os.path.expanduser("~"), "work"))
# # share with websockify process.(local not need persistent)
TOKEN_DIR        : Final[str] = os.environ.get('TOKEN_DIR', '/dev/shm/simplekvm/token')
JOB_DIR          : Final[str] = os.environ.get('JOB_DIR', '/dev/shm/simplekvm/job')

# # clout-init: net http://META_SRV/(uuid)/(meta-data|user-data) (domain.tpl)
# # clout-init: iso http://META_SRV/(uuid)/cidata.iso
# # iso.json  :     http://META_SRV/uri                          (same as clout-init iso)
# # META_SRV: Only for *KVMHOST* use. meta-data/user-data/cidata.iso and iso.json
META_SRV         : Final[str | None] = os.environ.get('META_SRV')
# # user control panel access mykey
CTRL_KEY         : Final[str] = os.environ.get('CTRL_KEY', 'P@ssw@rd4Display')
##################################################################
# # const define
DIR_CIDATA       : Final[str] = os.path.join(DATA_DIR, 'cidata')  # RWS  # share iso-meta/nocloud-meta data dir
DIR_DEVICE       : Final[str] = os.path.join(DATA_DIR, 'devices') # ROL  # local device template dir
DIR_DOMAIN       : Final[str] = os.path.join(DATA_DIR, 'domains') # ROL  # local domain template dir
DIR_META         : Final[str] = os.path.join(DATA_DIR, 'meta')    # ROL  # local cloud-init template dir
FILE_HOSTS       : Final[str] = os.path.join(DATA_DIR, 'hosts.json')
FILE_DEVS        : Final[str] = os.path.join(DATA_DIR, 'devices.json')
FILE_GOLDS       : Final[str] = os.path.join(DATA_DIR, 'golds.json')
FILE_ISO         : Final[str] = os.path.join(DATA_DIR, 'iso.json')
FILE_VARS        : Final[str] = os.path.join(DATA_DIR, 'vars.json')
LOCAL_NGX        : Final[str] = '127.0.0.1'
TMOUT_MINS       : Final[str] = '15' # secure_link/socat process timeout close minutes, default value
USER_PANEL       : Final[str] = '/guest.html'
URI_MAP          : Final[MappingProxyType[str, str]] = MappingProxyType({'vnc':'/novnc/vnc_lite.html','spice':'/spice/spice_auto.html','console':'/term/xterm.html'})
BAK_PREFIX       : Final[tuple[str]] = ('cidata/','devices/','domains/','meta/','devices.json','golds.json','hosts.json','iso.json','vars.json')
SSH_PREFIX       : Final[tuple[str]] = ('config','id_rsa','id_rsa.pub')
PKI_PREFIX       : Final[tuple[str]] = ('cacert.pem','clientkey.pem','clientcert.pem')
RESERVED_KEYWORD : Final[frozenset[str]] = frozenset({'vm_uuid','vm_arch','vm_create','vm_creater','META_SRV','vm_last_disk'})
DEFAULT_BUS      : Final[MappingProxyType[str, str]] = MappingProxyType({'disk':'virtio', 'cdrom':'sata'})
DEFAULT_MACHINE  : Final[MappingProxyType[str, str]] = MappingProxyType({'x86_64':'pc', 'aarch64':'virt'})

# # # # # # # # # # # # # # # # # # # # # # #

# # vm define default values
def VM_DEFAULT(arch:str, hostname:str):
    arch = arch.lower()
    default = { 'vm_ram_mb': 1024, 'vm_vcpus': 1, 'vm_arch': arch, 'vm_machine': DEFAULT_MACHINE.get(arch, 'virt'),'vm_uuid': str(uuid.uuid4()), 'vm_create': datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S') }
    if (arch == 'aarch64'):
        default.update({'vm_uefi':'/usr/share/AAVMF/AAVMF_CODE.fd'})
    return default;

def dumps():
    ACT_PARMS={k: v for k, v in os.environ.items() if k.upper().startswith('ACT_')}
    return {'DATA_DIR': DATA_DIR, 'TOKEN_DIR': TOKEN_DIR, 'ETCD_PREFIX': ETCD_PREFIX, 'ETCD_SRV': ETCD_SRV, 'ETCD_PORT': ETCD_PORT, 'ETCD_CA': ETCD_CA, 'ETCD_KEY': ETCD_KEY, 'ETCD_CERT': ETCD_CERT, 'META_SRV': META_SRV, 'MAIL':'johnyin.news@163.com','VERSION':'v1.1', **ACT_PARMS}
