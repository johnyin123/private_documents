# -*- coding: utf-8 -*-
import flask, logging, libvirt, json, uuid
import template, config, meta, utils, webutils, virt_oper
from typing import Any, Iterable, Optional, Set, List, Tuple, Union, Dict, Generator
from database import get_host
logger = logging.getLogger(__name__)

def clone(hostname:str, uuid:str):
    try:
        req_json = webutils.post_json()
        req_json['vm_uuid'] = uuid
        host = get_host().get_one(name=hostname)
        url = host.get('url')
        new_uuid = uuid.uuid4()
        with virt_session(url, uuid) as ctx:
            ret = virt_oper.lib.virt_clone(ctypes.byref(ctx), new_uuid.encode('utf-8'))
            if ret != 0:
                return utils.return_err(400, 'clone', lib.virt_strerror().decode("utf-8"))
        return utils.return_ok(f'clone {uuid} ok', uuid=new_uuid)
    except Exception as e:
        return utils.deal_except("clone", e), 400
