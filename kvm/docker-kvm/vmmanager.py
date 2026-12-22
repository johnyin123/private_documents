# -*- coding: utf-8 -*-
import flask, logging, libvirt, xml.dom.minidom, os, datetime, time, functools, json, shlex
import template, config, meta, utils, webutils
from typing import Iterable, Optional, Set, List, Tuple, Union, Dict, Generator
from database import get_device, get_gold, get_iso, get_guest
logger = logging.getLogger(__name__)

class VMManager:
    @staticmethod
    def detach_device(method:str, host:utils.AttrDict, uuid:str, dev:str)->str:
        # dev = sda/vda/mac address
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            domain = webutils.LibvirtDomain(dom)
            flags = webutils.dom_flags(domain.state)
            for disk in (d for d in domain.disks if d.get('dev') == dev):
                dom.detachDeviceFlags(disk.get('xml'), flags)
                # cdrom not delete media
                if disk.get('device') != 'disk':
                    return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
                webutils.refresh_all_pool(conn)
                logger.debug(f'remove disk {disk}')
                try:
                    conn.storageVolLookupByPath(disk['vol']).delete()
                except:
                    return utils.return_ok(f'detach_device {dev} ok', uuid=uuid, failed=disk['vol'])
                return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
            for net in (n for n in domain.nets if n.get('mac') == dev):
                dom.detachDeviceFlags(net['xml'], flags)
                return utils.return_ok(f'detach_device {dev} ok', uuid=uuid)
        raise utils.APIException(f'{dev} nofound on vm {uuid}')

    @staticmethod
    def display(method:str, host:utils.AttrDict, uuid:str, disp:str='', prefix:str='', timeout_mins:str=config.TMOUT_MINS)->str:
        expire=int(timeout_mins)
        XMLDesc_Secure = None
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            if not dom.isActive():
                raise utils.APIException(f'vm {uuid} not running')
            XMLDesc_Secure = dom.XMLDesc(libvirt.VIR_DOMAIN_XML_SECURE)
        access_tok = utils.secure_link(host.get('name'), uuid, config.CTRL_KEY, expire)
        if disp == 'console':
            return utils.return_ok(disp, uuid=uuid, display=f'{config.URI_MAP[disp]}?password=&path={prefix}/vm/websockify', token=uuid, disp=disp, expire=expire, access=access_tok)
        for item in xml.dom.minidom.parseString(XMLDesc_Secure).getElementsByTagName('graphics'):
            disp = item.getAttribute('type')
            return utils.return_ok(disp, uuid=uuid, display=f'{config.URI_MAP[disp]}?password={item.getAttribute("passwd")}&path={prefix}/vm/websockify', token=uuid, disp=disp, expire=expire, access=access_tok)
        raise utils.APIException('no graphic found')

    @staticmethod
    def websockify(method:str, host:utils.AttrDict, uuid:str, disp:str='', expire:str=config.TMOUT_MINS, token:str='')->str:
        def del_secs_ago(file_path: str, sec:int) -> bool:
            try:
                stat_info = os.stat(file_path)
                if (time.time() - stat_info.st_mtime) >= sec:
                    os.remove(sock_file)
            except FileNotFoundError:
                pass

        if disp not in config.URI_MAP:
            return utils.return_err(400, 'display', 'not allow')
        XMLDesc_Secure = None
        cmd_str = f'{os.path.abspath(os.path.dirname(__file__))}/console {shlex.quote(host.get("url"))} {shlex.quote(uuid)}'
        sock_file = f'/tmp/{disp}.display.{uuid}'
        server = f'unix_socket:{sock_file}'
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            if not dom.isActive():
                raise utils.APIException(f'vm {uuid} not running')
            XMLDesc_Secure = dom.XMLDesc(libvirt.VIR_DOMAIN_XML_SECURE)
        # vnc/console, is single conn, del exists socket file
        del_secs_ago(sock_file, -1 if disp != 'spice' else 60)
        if disp != 'console':
            for item in xml.dom.minidom.parseString(XMLDesc_Secure).getElementsByTagName('graphics'):
                listen = item.getAttribute('listen')
                port = item.getAttribute('port')
                if listen == '127.0.0.1' or listen == 'localhost':
                    # socat UNIX-LISTEN:{sock_file},unlink-early,reuseaddr,fork EXEC:"ssh user@host socat STDIO TCP:127.0.0.1:9999"
                    cmd_str = (
                     f'ssh -p {host.get("sshport")} {host.get("sshuser")}@{host.get("ipaddr")} "exit 0";'
                     f'ssh -p {host.get("sshport")} -O forward -L {sock_file}:{listen}:{port} {host.get("sshuser")}@{host.get("ipaddr")};'
                    )
                    if disp == 'vnc':
                        # first cancel exists master, vnc only allow one conn, spice multi conns
                        cmd_str = f'ssh -p {host.get("sshport")} -N -O cancel -o StreamLocalBindUnlink=yes -L {sock_file}:{listen}:{port} {host.get("sshuser")}@{host.get("ipaddr")} || true && ' + cmd_str;
                elif listen == '0.0.0.0':
                    server = f'{host.get("ipaddr")}:{port}'
                else:
                    raise utils.APIException(f'vm {uuid} graphic listen "{listen}" unknown')
        logger.debug(f'{uuid}, token={token}, disp={disp}, expire={expire}, server={server}, cmd={cmd_str}')
        cmd = ['timeout', '--preserve-status', '--verbose', f'{int(expire)}m', "bash", "-c", cmd_str ]
        msg, ret = utils.RunProc(uuid, cmd, False)
        logger.info('websockify %s:%s, %s: %s', 'OK' if ret==0 else 'ERR', msg, uuid, server)
        utils.file_save(os.path.join(config.TOKEN_DIR, uuid), f'{uuid}: {server}'.encode('utf-8'))
        return utils.return_ok('websockify', uuid=uuid)

    @staticmethod
    def delete(method:str, host:utils.AttrDict, uuid:str)->str:
        meta.del_metafiles(uuid)
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            webutils.refresh_all_pool(conn)
            domain = webutils.LibvirtDomain(dom)
            diskinfo = []
            # cdrom not delete media
            for disk in (d for d in domain.disks if d.get('device') == 'disk'):
                logger.debug(f'remove disk {disk}')
                try:
                    conn.storageVolLookupByPath(disk['vol']).delete()
                except:
                    keys = ['type', 'dev', 'vol']
                    diskinfo.append({k: disk[k] for k in keys if k in disk})
            try:
                dom.destroy()
            except:
                pass
            flags = libvirt.VIR_DOMAIN_UNDEFINE_NVRAM | libvirt.VIR_DOMAIN_UNDEFINE_MANAGED_SAVE | libvirt.VIR_DOMAIN_UNDEFINE_SNAPSHOTS_METADATA
            dom.undefineFlags(flags)
            return utils.return_ok(f'delete ok', uuid=uuid, failed=diskinfo)

    @staticmethod
    def xml(method:str, host:utils.AttrDict, uuid:str)->str:
        with webutils.libvirt_connect(host.url) as conn:
            return utils.return_ok(f'xml ok', xml=conn.lookupByUUIDString(uuid).XMLDesc(libvirt.VIR_DOMAIN_XML_INACTIVE))

    @staticmethod
    def list(method:str, host:utils.AttrDict, uuid:str=None)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            (model, memory, cpus, mhz, nodes, sockets, cores, threads) = conn.getInfo()
            if uuid:
                guest = webutils.LibvirtDomain(conn.lookupByUUIDString(uuid))._asdict()
                info ={'hostname':conn.getHostname(), 'freemem': f'{conn.getFreeMemory()//utils.MiB}MiB', 'totalmem':f'{memory}MiB', 'totalcpu':nodes*sockets*cores*threads, 'mhz':mhz}
            else:
                guest = [webutils.LibvirtDomain(result)._asdict() for result in conn.listAllDomains()]
                info ={'hostname':conn.getHostname(), 'freemem': f'{conn.getFreeMemory()//utils.MiB}MiB', 'totalmem':f'{memory}MiB', 'totalcpu':nodes*sockets*cores*threads, 'mhz':mhz, 'totalvm':len(guest),'active':conn.numOfDomains()}
                get_guest().Upsert(host.get('name'), host.get('arch'), guest)
            return utils.return_ok(f'list ok', host=info, guest=guest)

    @staticmethod
    def cdrom(method:str, host:utils.AttrDict, uuid:str, dev:str, req_json)->str:
        if not config.META_SRV or not config.META_SRV.strip():
            return utils.return_err(404, 'cdrom', 'META_SRV not set')
        iso = get_iso().get_one(name=req_json.get('isoname', ''))
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            domain = webutils.LibvirtDomain(dom)
            for disk in (d for d in domain.disks if d.get('device') == 'cdrom' and d.get('dev') == dev):
                if domain.state != libvirt.VIR_DOMAIN_RUNNING:
                    dom.detachDeviceFlags(disk['xml'], webutils.dom_flags(domain.state))
                dom.attachDeviceFlags(webutils.change_media(uuid, dev, iso.get('uri'), disk['bus'], 'http', config.META_SRV, 80))
                return utils.return_ok(f'{dev} change media ok', uuid=uuid)
        raise utils.APIException(f'vm {uuid} {dev} nofound')

    @staticmethod
    def stop(method:str, host:utils.AttrDict, uuid:str, force:str=None)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            if force:
                dom.destroy()
            else:
                dom.shutdown()
        return utils.return_ok(f'stop ok', uuid=uuid)

    @staticmethod
    def reset(method:str, host:utils.AttrDict, uuid:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            conn.lookupByUUIDString(uuid).reset()
        return utils.return_ok(f'reset ok', uuid=uuid)

    @staticmethod
    def start(method:str, host:utils.AttrDict, uuid:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            conn.lookupByUUIDString(uuid).create()
        return utils.return_ok(f'start ok', uuid=uuid)

    @staticmethod
    def ctrl_url(method:str, host:utils.AttrDict, uuid:str, epoch:str)->str:
        tmout = int((int(epoch) - datetime.datetime.now().timestamp()) // 60)
        access_tok = utils.secure_link(host.get('name'), uuid, config.CTRL_KEY, tmout)
        return utils.return_ok('ctrl ui', uuid=uuid, url=config.USER_PANEL, token=access_tok, expire=f'{datetime.datetime.fromtimestamp(int(epoch))}')

    @staticmethod
    def blksize(method:str, host:utils.AttrDict, uuid:str, dev:str)->str:
         with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            return utils.return_ok(f'blksize', uuid=uuid, dev=dev, size=f'{dom.blockInfo(dev)[0]//utils.MiB}MiB')

    @staticmethod
    def desc(method:str, host:utils.AttrDict, uuid:str, vm_desc:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            dom.setMetadata(libvirt.VIR_DOMAIN_METADATA_DESCRIPTION, vm_desc, None, None, webutils.dom_flags(webutils.LibvirtDomain(dom).state))
            return utils.return_ok(f'modify desc', uuid=uuid)

    @staticmethod
    def setmem(method:str, host:utils.AttrDict, uuid:str, vm_ram_mb:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            dom.setMemoryFlags(int(vm_ram_mb)*utils.KiB, webutils.dom_flags(webutils.LibvirtDomain(dom).state))
            return utils.return_ok(f'setMemory', uuid=uuid)

    @staticmethod
    def setcpu(method:str, host:utils.AttrDict, uuid:str, vm_vcpus:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            dom.setVcpusFlags(int(vm_vcpus), webutils.dom_flags(webutils.LibvirtDomain(dom).state))
            return utils.return_ok(f'setVcpus', uuid=uuid)

    @staticmethod
    def metadata(method:str, host:utils.AttrDict, uuid:str, req_json)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            domain = webutils.LibvirtDomain(dom)
            mdconfig = domain.mdconfig
            entry = {key: val for key, val in req_json.items() if key not in config.RESERVED_KEYWORD}
            # if not entry:
            #     return utils.return_err(400, 'set metadata', 'not support')
            mdconfig.update(entry)
            meta_str = "".join(f'<{str(k)}>{str(v)}</{str(k)}>' for k, v in mdconfig.items())
            dom.setMetadata(libvirt.VIR_DOMAIN_METADATA_ELEMENT, f'<meta>{meta_str}</meta>', 'mdconfig', 'urn:iso-meta', webutils.dom_flags(domain.state),)
            # mdconfig.update({'vm_uuid':uuid})
            # meta.gen_metafiles(**mdconfig)
        return utils.return_ok(f'set metadata', uuid=uuid, warn='no metadata iso regenerate')

    @staticmethod
    def netstat(method:str, host:utils.AttrDict, uuid:str, dev:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            for net in (n for n in webutils.LibvirtDomain(dom).nets if n.get('mac') == dev):
                stats = dom.interfaceStats(net['dev'])
                return utils.return_ok(f'netstat', uuid=uuid, dev=dev, stats={'rx':stats[0], 'tx':stats[4]})
        raise utils.APIException(f'vm {uuid} dev="{dev}" nofound')

    @staticmethod
    def revert_snapshot(method:str, host:utils.AttrDict, uuid:str, name:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            dom.revertToSnapshot(dom.snapshotLookupByName(name))
        return utils.return_ok(f'revert', uuid=uuid)

    @staticmethod
    def delete_snapshot(method:str, host:utils.AttrDict, uuid:str, name:str)->str:
        with webutils.libvirt_connect(host.get('url')) as conn:
            conn.lookupByUUIDString(uuid).snapshotLookupByName(name).delete()
        return utils.return_ok(f'delete_snapshot', uuid=uuid)

    @staticmethod
    def snapshot(method:str, host:utils.AttrDict, uuid:str, name:str=None)->str:
        xml_tpl = """<domainsnapshot><name>{snapshot_name}</name></domainsnapshot>"""
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            if method == "POST":
                dom.snapshotCreateXML(xml_tpl.format(snapshot_name=name if name else datetime.datetime.now().strftime('%Y%m%d%H%M%S')), libvirt.VIR_DOMAIN_SNAPSHOT_CREATE_ATOMIC)
            curr=""
            try:
                curr=dom.snapshotCurrent().getName()
            except libvirt.libvirtError as e:
                pass
            return utils.return_ok(f'snapshot', uuid=uuid, num=dom.snapshotNum(), names=dom.snapshotListNames(), current=curr)

    @staticmethod
    def ipaddr(method:str, host:utils.AttrDict, uuid:str)->str:
        def convert_data(data):
            return {value['hwaddr'] if value['hwaddr'] else 'n/a': {'name': name, 'addrs': [{'addr':addr['addr'],'type':{0:'ipv4',1:'ipv6'}.get(addr['type'],'?')}for addr in value['addrs']]} for name, value in data.items() if name != 'lo' and value['addrs'] is not None}
        with webutils.libvirt_connect(host.get('url')) as conn:
            dom = conn.lookupByUUIDString(uuid)
            leases = {} # dom.interfaceAddresses(source=libvirt.VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE)
            arp = {} # dom.interfaceAddresses(source=libvirt.VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_ARP)
            agent = dom.interfaceAddresses(source=libvirt.VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_AGENT)
            return utils.return_ok('get_ipaddr ok', uuid=uuid, **{**convert_data(leases), **convert_data(arp), **convert_data(agent)})
