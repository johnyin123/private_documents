# -*- coding: utf-8 -*-
import logging
import template, config, meta, utils, webutils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def create(hostname:str):
    try:
        host = get_host().get_one(name=hostname)
        req_json = webutils.post_json()
        req_json['vm_creater'] = webutils.login_name()
        req_json = {**config.VM_DEFAULT(host.get('arch'), host.get('name')), **req_json}
        meta.gen_metafiles(**req_json)
        with virt_oper.VirtContext(host.get('url')) as vm:
            vm.define(template.DomainTemplate(host.get('tpl')).render(**req_json))
        return utils.return_ok(f'create vm on {host.get("name")} ok', uuid=req_json['vm_uuid'])
    except Exception as e:
        return utils.deal_except("create", e), 400
