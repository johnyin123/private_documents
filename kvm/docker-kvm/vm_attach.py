# -*- coding: utf-8 -*-
import flask, logging, json, os
import template, config, utils, webutils, virt_oper
from database import get_host, get_device, get_gold
logger = logging.getLogger(__name__)
def attach_device(hostname:str, uuid:str):
    try:
        req_json = webutils.post_json()
        req_json['vm_uuid'] = uuid
        host = get_host().get_one(name=hostname)
        dev = get_device().get_one(name=flask.request.args.get("dev", default=None, type=None), kvmhost=hostname)
        tpl = template.DeviceTemplate(dev.get('tpl'))
        gold_name = req_json.get('gold', '')
        if len(gold_name) != 0:
            uri = get_gold().get_one(name=gold_name, arch=host.get("arch")).get("uri")
            req_json['gold'] = f'http://{config.LOCAL_NGX}{uri}'  # golds qcow2 cached in local http
        bus_type = req_json.get('vm_disk_bus', config.DEFAULT_BUS.get(tpl.devtype, None))
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            if bus_type is not None:
                dominfo = vm.get_domain_info()
                req_json['vm_last_disk'] = dominfo.get(f'last_{bus_type}', dominfo.get('last_sata'));
            if tpl.action:
                _dir = os.path.join(config.JOB_DIR, uuid)
                utils.file_save(os.path.join(_dir, "cmd"), tpl.action.encode("utf-8"))
                utils.file_save(os.path.join(_dir, "input.json"), json.dumps(req_json).encode("utf-8"))
                env = {'URL':host.get('url'), 'TYPE':tpl.devtype, 'HOSTIP':host.get('ipaddr'), 'SSHPORT':str(host.get('sshport')), 'SSHUSER':host.get('sshuser')}
                env_str = "\n".join(f"{k}={v}" for k, v in env.items())
                utils.file_save(os.path.join(_dir, "env"), env_str.encode("utf-8"))
                utils.file_save(os.path.join(_dir, "dev.xml"), tpl.render(**req_json).encode("utf-8"))
                return utils.return_ok(f'attach job', uuid=uuid), 200, { 'X-Accel-Redirect': f'/proc_job/{uuid}' }
            else:
                vm.attach(tpl.render(**req_json))
        return utils.return_ok(f'attach {dev.name} device ok, if live attach, maybe need reboot', uuid=uuid)
    except Exception as e:
        return utils.deal_except("attach_device", e), 400
