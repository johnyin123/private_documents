# -*- coding: utf-8 -*-
import flask, logging, libvirt, json
import template, config, meta, utils, webutils
from typing import Any, Iterable, Optional, Set, List, Tuple, Union, Dict, Generator
from database import get_host, get_device, get_gold, get_iso, get_guest
import vmmanager
logger = logging.getLogger(__name__)

def create(hostname:str)->str:
        host = get_host().get_one(name=hostname)
        req_json = webutils.post_json()
        req_json['vm_creater'] = webutils.login_name()
        req_json = {**config.VM_DEFAULT(host.get('arch'), host.get('name')), **req_json}
        meta.gen_metafiles(**req_json)
        with webutils.libvirt_connect(host.get('url')) as conn:
            try:
                conn.lookupByUUIDString(req_json['vm_uuid'])
                return utils.return_err(400, f'create', f'Domain {req_json["vm_uuid"]} already exists')
            except libvirt.libvirtError:
                conn.defineXML(template.DomainTemplate(host.get('tpl')).render(**req_json))
        return utils.return_ok(f'create vm on {host.get("name")} ok', uuid=req_json['vm_uuid'])
