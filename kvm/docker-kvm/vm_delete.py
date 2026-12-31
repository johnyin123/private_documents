# -*- coding: utf-8 -*-
import flask, logging
import template, config, meta, utils, webutils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def delete(hostname:str, uuid:str):
    try:
        diskinfo = []
        host = get_host().get_one(name=hostname)
        meta.del_metafiles(uuid)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vminfo = vm.get_domain_info()
            vm.refresh_all_pool()
            for disk in (d for d in vminfo.get('disks') if d.get('device') == virt_oper.D_DEV_DISK):
                try:
                    vm.delete_vol(disk['vol'])
                except:
                    keys = ['type', 'dev', 'vol']
                    diskinfo.append({k: disk[k] for k in keys if k in disk})
            vm.destroy()
        return utils.return_ok(f'delete ok', uuid=uuid, failed=diskinfo)
    except Exception as e:
        return utils.deal_except("delete", e), 400
