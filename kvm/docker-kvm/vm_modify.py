# -*- coding: utf-8 -*-
import flask, logging
import utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def setcpu(hostname:str, uuid:str):
    try:
        vm_vcpus = flask.request.args.get("vm_vcpus", default=0, type=int)
        if vm_vcpus <= 0:
            raise utils.APIException(f'vm {uuid} cpus="{vm_vcpus}" invalid')
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vm.setcpu(vm_vcpus)
        return utils.return_ok(f'setVcpus', uuid=uuid)
    except Exception as e:
        return utils.deal_except("setVcpus", e), 400

def setmem(hostname:str, uuid:str):
    try:
        vm_ram_mb = flask.request.args.get("vm_ram_mb", default=0, type=int)
        if vm_ram_mb <= 128:
            raise utils.APIException(f'vm {uuid} ram_mb="{vm_ram_mb}(MiB)" invalid')
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vm.setmem(vm_ram_mb)
        return utils.return_ok(f'setMemory', uuid=uuid)
    except Exception as e:
        return utils.deal_except("setMemory", e), 400

def setdesc(hostname:str, uuid:str):
    try:
        vm_desc = flask.request.args.get("vm_desc", default=None, type=str)
        if vm_desc is None:
            raise utils.APIException(f'vm {uuid} desc NULL"')
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vm.setdesc(vm_desc)
        return utils.return_ok(f'modify desc', uuid=uuid)
    except Exception as e:
        return utils.deal_except("modify desc", e), 400
