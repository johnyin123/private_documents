# -*- coding: utf-8 -*-
import logging
import utils, webutils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def migrate(src_host:str, uuid:str, dst_host:str):
    try:
        req_json = webutils.post_json()
        req_json['vm_uuid'] = uuid
        s_host = get_host().get_one(name=src_host)
        s_url = s_host.get('url')
        d_host = get_host().get_one(name=dst_host)
        d_url = d_host.get('url')
        logger.debug(f'migrate {dst_host} {d_url}')
        with virt_oper.VirtContext(s_url, uuid) as vm:
            with virt_oper.VirtContext(d_url) as mig_host:
                vm.migrate_to(mig_host)
        return utils.return_ok(f'migrage to {dst_host} ok', uuid=uuid)
    except Exception as e:
        return utils.deal_except("migrate", e), 400
