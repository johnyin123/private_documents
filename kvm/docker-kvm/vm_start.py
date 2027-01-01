# -*- coding: utf-8 -*-
import flask, logging
import utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def start(hostname:str, uuid:str):
    try:
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            vm.start()
        return utils.return_ok(f'start ok', uuid=uuid)
    except Exception as e:
        return utils.deal_except("start", e), 400

def stop(hostname:str, uuid:str):
    try:
        force = flask.request.args.get("force", None)
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            if force:
                vm.stop()
            else:
                vm.poweroff()
        return utils.return_ok(f'stop ok', uuid=uuid)
    except Exception as e:
        return utils.deal_except("stop", e), 400

def reset(hostname:str, uuid:str):
    try:
        host = get_host().get_one(name=hostname)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
                vm.reset()
        return utils.return_ok(f'reset ok', uuid=uuid)
    except Exception as e:
        return utils.deal_except("reset", e), 400
