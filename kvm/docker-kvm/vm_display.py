# -*- coding: utf-8 -*-
import flask, logging
import config, utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

from types import MappingProxyType
from typing import Final
gfx_types : Final[MappingProxyType[int, str]] = MappingProxyType({virt_oper.E_GFX_TYPE_VNC:"vnc", virt_oper.E_GFX_TYPE_SPICE:"spice"})

def display(hostname:str, uuid:str):
    try:
        host = get_host().get_one(name=hostname)
        disp = flask.request.args.get("disp", '')
        prefix = flask.request.args.get("prefix", '')
        expire = int(config.TMOUT_MINS)
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            if not vm.is_running():
                raise utils.APIException(f'vm {uuid} not running')
            access_tok = utils.secure_link(host.get('name'), uuid, config.CTRL_KEY, expire)
            if disp == 'console':
                return utils.return_ok(disp, uuid=uuid, display=f'{config.URI_MAP[disp]}?password=&path={prefix}/vm/websockify', token=uuid, disp=disp, expire=expire, access=access_tok)
            vminfo = vm.get_domain_info()
            graphic = vminfo.get('graphics')
            if graphic.get('type') != 0:
                disp = gfx_types.get(graphic.get('type'))
                return utils.return_ok(disp, uuid=uuid, display=f'{config.URI_MAP[disp]}?password={graphic.get("passwd", "")}&path={prefix}/vm/websockify', token=uuid, disp=disp, expire=expire, access=access_tok)
        raise utils.APIException('no graphic found')
    except Exception as e:
        return utils.deal_except("vm_display", e), 400
