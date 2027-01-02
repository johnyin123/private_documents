# -*- coding: utf-8 -*-
from typing import Any, Generator
from collections.abc import Iterable
import flask, logging, libvirt, base64, json, contextlib, xml.dom.minidom, functools, copy
import config, utils
logger = logging.getLogger(__name__)

def post_json() -> dict[str, Any]:
    payload = flask.request.get_json(silent=True, force=True)
    if not isinstance(payload, dict):
        return {}
    return { k: v for k, v in payload.items() if k not in config.RESERVED_KEYWORD }

def copy_list_remove_keys(arr:list, *keys)-> list[dict[str, Any]]:
    keys_to_remove = set(keys)
    return [ {k: copy.deepcopy(v) for k, v in dic.items() if k not in keys_to_remove} for dic in arr ]

def copy_dict_remove_keys(data: dict[str, Any], *keys: str) -> dict[str, Any]:
    keys_to_remove = set(keys)
    def _recurse(node: Any) -> Any:
        if isinstance(node, dict):
            return {k: _recurse(v) for k, v in node.items() if k not in keys_to_remove}
        elif isinstance(node, list):
            return [_recurse(item) for item in node]
        return copy.deepcopy(node) 

    return _recurse(data)

def login_name()-> str:
    authorization = flask.request.headers.get('Authorization', flask.request.cookies.get('token', ''))
    def decode_jwt(token:str)-> dict:
        def decode_segment(segment):
            # Add padding if necessary
            segment += '=' * (4 - len(segment) % 4)
            return json.loads(base64.urlsafe_b64decode(segment).decode('utf-8'))

        try:
            header, payload, signature = token.split('.')
        except ValueError:
            return {}
        return { 'header': decode_segment(header), 'payload': decode_segment(payload), }

    if authorization.startswith('Bearer '):
        authorization = authorization.split(' ')[1]
    return decode_jwt(authorization).get('payload', {}).get('username', 'n/a')


def dom_flags(state):
    if state == libvirt.VIR_DOMAIN_RUNNING:
        return libvirt.VIR_DOMAIN_AFFECT_CONFIG | libvirt.VIR_DOMAIN_AFFECT_LIVE
    return libvirt.VIR_DOMAIN_AFFECT_CONFIG

def change_media(uuid:str, dev:str, isofile:str, bus:str, protocol:str, srv_addr:str, srv_port:int)->str:
    if not isofile: # None or empty
        isofile=f'/{uuid}/cidata.iso'
    return f'<disk type="network" device="cdrom"><driver name="qemu" type="raw"/><source protocol="{protocol}" name="{isofile}"><host name="{srv_addr}" port="{srv_port}"/><ssl verify="no"/></source><target dev="{dev}" bus="{bus}"/><readonly/></disk>'
    # <readahead size='65536'/><timeout seconds='6'/></source>

def libvirt_callback(ctx, err):
    pass
libvirt.registerErrorHandler(f=libvirt_callback, ctx=None)

@contextlib.contextmanager
def libvirt_connect(uri: str)-> Generator:
    with contextlib.closing(libvirt.open(uri)) as conn:
        yield conn

class LibvirtDomain:
    def __init__(self, dom):
        self.XMLDesc = dom.XMLDesc()
        self.uuid = dom.UUIDString()
        self.state, self.maxmem, self.curmem, self.curcpu, self.cputime = dom.info()

    @functools.cache
    def _asdict(self):
        state = {
            libvirt.VIR_DOMAIN_NOSTATE:'NOSTATE',libvirt.VIR_DOMAIN_RUNNING:'RUNNING',libvirt.VIR_DOMAIN_BLOCKED:'BLOCKED',libvirt.VIR_DOMAIN_PAUSED:'PAUSED',
            libvirt.VIR_DOMAIN_SHUTDOWN:'SHUTDOWN',libvirt.VIR_DOMAIN_SHUTOFF:'SHUTOFF',libvirt.VIR_DOMAIN_CRASHED:'CRASHED',libvirt.VIR_DOMAIN_PMSUSPENDED:'SUSPEND',
        }.get(self.state,'?')
        return {
            'uuid':self.uuid, 'desc':self.desc,
            'curcpu':self.curcpu, 'curmem':self.curmem,
            'maxcpu':self.maxcpu, 'maxmem':self.maxmem,
            'mdconfig': self.mdconfig,
            'cputime':self.cputime, 'state':state,
            'disks': copy_list_remove_keys(self.disks, 'xml'),
            'nets': copy_list_remove_keys(self.nets, 'dev', 'xml'),
        }

    @property
    @functools.cache
    def next_disk(self):
        vlst = {'vd':ord('a'),'sd':ord('a'),'hd':ord('a')}
        for disk in xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('disk'):
            if disk.getAttribute('device') not in config.DEFAULT_BUS:
                continue
            dev = disk.getElementsByTagName('target')[0].getAttribute('dev')
            vlst[dev[:2]] = ord(dev[-1])+1
        return {'virtio':chr(vlst['vd']), 'scsi':chr(vlst['sd']), 'sata':chr(vlst['sd']), 'ide':chr(vlst['hd'])}

    @property
    @functools.cache
    def mdconfig(self)->dict:
        data_dict = {}
        for metadata in xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('metadata'):
            for mdconfig in metadata.getElementsByTagName('mdconfig:meta'):
                for node in mdconfig.childNodes:
                    if node.nodeType == xml.dom.minidom.Node.ELEMENT_NODE:
                        # Remove leading and trailing whitespace from the text content
                        text = node.firstChild.nodeValue.strip() if node.firstChild else ''
                        tagname = node.tagName[len('mdconfig:'):] if node.tagName.startswith('mdconfig:') else node.tagName
                        data_dict[tagname] = text
        return data_dict

    @property
    @functools.cache
    def desc(self):
        try:
            return xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('description')[0].firstChild.data
        except:
            return ''

    @property
    @functools.cache
    def disks(self):
        disk_lst = []
        for disk in xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('disk'):
            device = disk.getAttribute('device')
            if device not in config.DEFAULT_BUS:
                continue
            dtype = disk.getAttribute('type')
            dev = disk.getElementsByTagName('target')[0].getAttribute('dev')
            bus = disk.getElementsByTagName('target')[0].getAttribute('bus')
            # # cdrom.null.tpl not source!!
            entry = {'device':device, 'type':dtype, 'bus':bus, 'dev':dev, 'vol':'', 'xml': disk.toxml()}
            sources = [n for n in disk.childNodes if n.nodeType == xml.dom.Node.ELEMENT_NODE and n.tagName == 'source']
            for src in sources:
                if dtype == 'file':
                    entry.update({'type':dtype, 'vol':src.getAttribute('file')})
                elif dtype == 'network':
                    protocol = src.getAttribute('protocol')
                    if protocol == 'rbd':
                        entry.update({'type':protocol, 'vol':src.getAttribute('name')})
                    elif protocol == 'http' or protocol == 'https':
                        entry.update({'type':protocol, 'vol':src.getAttribute('name')})
                    else:
                        raise utils.APIException(f'disk unknown type={dtype} protocol={protocol}')
                else:
                    raise utils.APIException(f'disk unknown type={dtype}')
            disk_lst.append(entry.copy())
        return disk_lst

    @property
    @functools.cache
    def nets(self):
        net_lst = []
        for net in xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('interface'):
            entry = { 'type':net.getAttribute('type'), 'dev':'', 'model':'', 'mac':net.getElementsByTagName('mac')[0].getAttribute('address'), 'xml':net.toxml()}
            if net.getElementsByTagName('target'):
                entry.update({'dev': net.getElementsByTagName('target')[0].getAttribute('dev')})
            if net.getElementsByTagName('model'):
                entry.update({'model': net.getElementsByTagName('model')[0].getAttribute('type')})
            # source = net.getElementsByTagName('source')[0].getAttribute('network') ?
            # source = net.getElementsByTagName('source')[0].getAttribute('bridge') ?
            net_lst.append(entry.copy())
        return net_lst

    @property
    @functools.cache
    def maxcpu(self):
        return int(xml.dom.minidom.parseString(self.XMLDesc).getElementsByTagName('vcpu')[0].firstChild.data)
