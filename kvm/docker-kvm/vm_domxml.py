# -*- coding: utf-8 -*-
import logging
import utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def domain_xml(hostname:str, uuid:str):
    try:
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            return utils.return_ok(f'xml ok', xml=vm.domxml())
    except Exception as e:
        return utils.deal_except('domain_xml', e), 400
