# -*- coding: utf-8 -*-
import ctypes, flask, logging, libvirt, json, uuid
import utils, webutils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def clone(hostname:str, tpl_uuid:str):
    try:
        req_json = webutils.post_json()
        req_json['vm_uuid'] = tpl_uuid
        host = get_host().get_one(name=hostname)
        url = host.get('url')
        new_uuid = str(uuid.uuid4())
        with virt_oper.VirtContext(url, tpl_uuid) as vm:
            vm.clone(new_uuid)
        return utils.return_ok(f'clone {tpl_uuid} ok', uuid=new_uuid)
    except Exception as e:
        return utils.deal_except("clone", e), 400
