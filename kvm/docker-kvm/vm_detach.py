# -*- coding: utf-8 -*-
import flask, logging
import utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)
def detach_device(hostname:str, uuid:str):
    # dev = sda/vda/mac address
    try:
        host = get_host().get_one(name=hostname)
        dev = flask.request.args.get("dev", default=None, type=None)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vminfo = vm.get_domain_info()
            for disk in (d for d in vminfo.get('disks') if d.get('dev') == dev):
                vm.detach(disk.get('xml'))
                # cdrom not delete media
                if disk.get('device') != virt_oper.D_DEV_DISK:
                    return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
                vm.refresh_all_pool()
                logger.debug(f'remove disk {disk}')
                try:
                    vm.delete_vol(disk['vol'])
                except:
                    return utils.return_ok(f'detach_device {dev} ok', uuid=uuid, failed=disk['vol'])
                return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
            for net in (n for n in vminfo.get('nets') if n.get('mac') == dev):
                vm.detach(net.get('xml'))
                return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
    except Exception as e:
        return utils.deal_except("detach_device", e), 400
    raise utils.APIException(f'{dev} nofound on vm {uuid}')
