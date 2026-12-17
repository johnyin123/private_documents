# -*- coding: utf-8 -*-
import flask, logging, libvirt, json, os
import template, config, meta, utils, webutils
from typing import Any, Iterable, Optional, Set, List, Tuple, Union, Dict, Generator
from database import get_host, get_device, get_gold, get_iso, get_guest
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
        if bus_type is not None:
            req_json['vm_disk_bus'] = bus_type
            with webutils.libvirt_connect(host.get('url')) as conn:
                req_json['vm_last_disk'] = webutils.LibvirtDomain(conn.lookupByUUIDString(uuid)).next_disk[bus_type]
        if tpl.action:
            _dir = os.path.join(config.JOB_DIR, uuid)
            utils.file_save(os.path.join(_dir, "cmd"), tpl.action.encode("utf-8"))
            utils.file_save(os.path.join(_dir, "input.json"), json.dumps(req_json).encode("utf-8"))
            env = {'URL':host.get('url'), 'TYPE':tpl.devtype, 'HOSTIP':host.get('ipaddr'), 'SSHPORT':str(host.get('sshport')), 'SSHUSER':host.get('sshuser')}
            env_str = "\n".join(f"{k}={v}" for k, v in env.items())
            utils.file_save(os.path.join(_dir, "env"), env_str.encode("utf-8"))
            utils.file_save(os.path.join(_dir, "dev.xml"), tpl.render(**req_json).encode("utf-8"))
            return utils.return_ok(f'attach job', uuid=uuid), 200, { 'X-Accel-Redirect': f'/proc_job/{uuid}' }
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            dom.attachDeviceFlags(tpl.render(**req_json), webutils.dom_flags(webutils.LibvirtDomain(dom).state))
        return utils.return_ok(f'attach {dev.name} device ok, if live attach, maybe need reboot', uuid=uuid)
    except Exception as e:
        return utils.deal_except("attach_device", e), 400
