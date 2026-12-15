# -*- coding: utf-8 -*-
import flask, logging, libvirt, json
import template, config, meta, utils
from typing import Any, Iterable, Optional, Set, List, Tuple, Union, Dict, Generator
from database import get_host, get_device, get_gold, get_iso, get_guest
import vmmanager
logger = logging.getLogger(__name__)

def post_json() -> Dict[str, Any]:
    payload = flask.request.get_json(silent=True, force=True)
    if not isinstance(payload, dict):
        return {}
    return { k: v for k, v in payload.items() if k not in config.RESERVED_KEYWORD }

def attach_job(req_json:Dict[str, Any], host:utils.AttrDict, device:utils.AttrDict, tpl:template.DeviceTemplate)->Generator:
    gold_name = req_json.get('gold', '')
    if len(gold_name) != 0:
        uri = get_gold().get_one(name=gold_name, arch=host.get("arch")).get("uri")
        req_json['gold'] = f'http://{config.LOCAL_NGX}{uri}'  # golds qcow2 cached in local http
    try:
        # all env must string
        env = {'URL':host.get('url'), 'TYPE':tpl.devtype, 'HOSTIP':host.get('ipaddr'), 'SSHPORT':str(host.get('sshport')), 'SSHUSER':host.get('sshuser')}
        bus_type = req_json.get('vm_disk_bus', config.DEFAULT_BUS.get(tpl.devtype, None))
        if bus_type is not None:
            req_json['vm_disk_bus'] = bus_type
            with vmmanager.libvirt_connect(host.get('url')) as conn:
                req_json['vm_last_disk'] = vmmanager.LibvirtDomain(conn.lookupByUUIDString(req_json['vm_uuid'])).next_disk[bus_type]
        if tpl.action:
            redirect = True if logger.isEnabledFor(logging.DEBUG) else False
            cmd = ['bash', '-eux', tpl.action] if logger.isEnabledFor(logging.DEBUG) else ['bash', '-eu', tpl.action]
            for line in utils.ProcList().wait_proc(req_json['vm_uuid'], cmd, 0, redirect, json.dumps(req_json, indent=4, default=str), **env):
                logger.debug(line.strip())
                yield line
        with vmmanager.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(req_json['vm_uuid'])
            dom.attachDeviceFlags(tpl.render(**req_json), vmmanager.dom_flags(vmmanager.LibvirtDomain(dom).state))
        yield utils.return_ok(f'attach {device.name} device ok, if live attach, maybe need reboot', uuid=req_json['vm_uuid'])
    except Exception as e:
        yield utils.deal_except(f'attach {device.name} device', e)

def attach_device(hostname:str, uuid:str):
    try:
        req_json = post_json()
        req_json['vm_uuid'] = uuid
        host = get_host().get_one(name=hostname)
        dev = get_device().get_one(name=flask.request.args.get("dev", default=None, type=None), kvmhost=hostname)
        tpl = template.DeviceTemplate(dev.get('tpl'))
        return flask.Response(attach_job(req_json, host, dev, tpl), mimetype="text/event-stream", headers={ "Cache-Control": "no-cache", "X-Accel-Buffering": "no", },)
    except Exception as e:
        return utils.deal_except("attach_device", e), 400
