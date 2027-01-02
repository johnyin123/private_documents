 # -*- coding: utf-8 -*-
import logging
import utils, webutils, virt_oper
from database import get_host, get_guest
logger = logging.getLogger(__name__)

def vm_list(hostname:str, uuid:str=None):
    try:
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            node = vm.get_node_info()
            info ={'hostname':node.get('hostname'), 'freemem': f'{node.get("freemem")//utils.MiB}MiB', 'totalmem':f'{node.get("memory")}MiB', 'totalcpu': node.get('odes')*node.get('sockets')*node.get('cores')*node.get('threads'), 'mhz':node.get('mhz'), 'totalvm':node.get('totalvm'),'active':node.get('active')}
            if uuid:
                guest = webutils.copy_dict_remove_keys(vm.get_domain_info(), 'xml', 'graphics', 'last_virtio', 'last_ide', 'last_sata')
            else:
                guest = [ webutils.copy_dict_remove_keys(vm.get_domain_info(result), 'xml', 'graphics', 'last_virtio', 'last_ide', 'last_sata') for result in vm.all_vm_uuids()]
                get_guest().Upsert(host.get('name'), host.get('arch'), guest)
            return utils.return_ok(f'list ok', host=info, guest=guest)
    except Exception as e:
        return utils.deal_except("list", e), 400
