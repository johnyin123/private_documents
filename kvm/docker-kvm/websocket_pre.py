# -*- coding: utf-8 -*-
import flask, logging, os, time, shlex
import config, utils, virt_oper
from database import get_host
logger = logging.getLogger(__name__)

def del_secs_ago(file_path: str, sec:int) -> bool:
    try:
        stat_info = os.stat(file_path)
        if (time.time() - stat_info.st_mtime) >= sec:
            os.remove(file_path)
    except FileNotFoundError:
        pass

def websockify(hostname:str, uuid:str):
    try:
        host = get_host().get_one(name=hostname)
        disp = flask.request.args.get('disp', '')
        expire = flask.request.args.get('expire', config.TMOUT_MINS)
        token = flask.request.args.get('token', '')
        if disp not in config.URI_MAP:
            return utils.return_err(400, 'display', 'not allow')
        cmd_str = f'{os.path.abspath(os.path.dirname(__file__))}/console {shlex.quote(host.get("url"))} {shlex.quote(uuid)}'
        sock_file = f'/tmp/{disp}.display.{uuid}'
        server = f'unix_socket:{sock_file}'
        with virt_oper.VirtContext(host.get('url'), uuid) as vm:
            if not vm.is_running():
                raise utils.APIException(f'vm {uuid} not running')
            vminfo = vm.get_domain_info()
            # vnc/console, is single conn, del exists socket file
            del_secs_ago(sock_file, -1 if disp != 'spice' else 60)
            if disp != 'console':
                graphic = vminfo.get('graphics')
                listen = graphic.get('listen')
                port = graphic.get('port')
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
    except Exception as e:
        return utils.deal_except("websocket_pre", e), 400
