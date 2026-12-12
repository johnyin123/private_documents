# -*- coding: utf-8 -*-
from typing import Iterable, Optional, Set, List, Tuple, Union, Dict, Generator, Any
import libvirt, json, io, os, tempfile, logging, base64, hashlib, datetime, requests
import multiprocessing, threading, subprocess, signal, time, tarfile, glob
logger = logging.getLogger(__name__)
KiB = 1024 ** 1
MiB = 1024 ** 2
GiB = 1024 ** 3
import time, functools
def time_use(func):
    @functools.wraps(func)
    def wrapper(*args, **kwargs):
        start_time = time.perf_counter()
        result = func(*args, **kwargs)
        runtime = time.perf_counter() - start_time
        logger.warning(f"Execution of '{func.__name__}' took {runtime:.4f} seconds.")
        return result
    return wrapper

class APIException(Exception):
    pass

class AttrDict(dict):
    def __getattr__(self, key):
        try:
            return self[key]
        except KeyError:
            raise AttributeError(f"'{type(self).__name__}' object has no attribute '{key}'")

######################################################################
import pickle, atexit, fcntl
from multiprocessing import shared_memory
from contextlib import contextmanager
@contextmanager
def named_atomic_lock(lck_name):
    # LOCK_EX: acquire an exclusive lock, blocking operation
    # LOCK_NB: non-blocking, will raise BlockingIOError if lock is held
    with open(f'/tmp/{lck_name}.lock', 'w') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        try:
            yield f
        finally:
            fcntl.flock(f, fcntl.LOCK_UN)

class ShmListStore:
    def __init__(self, name: Optional[str] = None, size: int = 10*KiB):
        self._name = name
        self._size = size
        try:
            self._shm = shared_memory.SharedMemory(name=name, create=True, size=size, track=False)
            logger.debug(f'{self._shm} INIT')
            self._atomic_op(self._dump_data, [])
            atexit.register(self.cleanup_creator)
        except FileExistsError:
            self._shm = shared_memory.SharedMemory(name=name, create=False, track=False)
            logger.debug(f'{self._shm} exists')
            atexit.register(self.cleanup_worker)

    def cleanup_creator(self):
        if hasattr(self, '_shm'):
            try:
                self._shm.close()
                self._shm.unlink() # Unlink only once
                logger.warning(f'Creator cleanup {self._shm}')
            except FileNotFoundError:
                pass
            except Exception as e:
                logger.error(f'Creator cleanup: {type(e).__name__} {str(e)}')

    def cleanup_worker(self):
        if hasattr(self, '_shm'):
            try:
                self._shm.close()
                logger.warning(f'Worker cleanup {self._shm}')
            except Exception as e:
                logger.error(f'Worker cleanup: {type(e).__name__} {str(e)}')

    def __len__(self):
        return len(self._atomic_op(self._load_data))

    def __iter__(self):
        return iter(self._atomic_op(self._load_data).copy())

    def _dump_data(self, data: List[Dict]) -> None:
        pickled_data = pickle.dumps(data)
        logger.debug(f'{self._shm} dump_data {len(pickled_data)}')
        if len(pickled_data) > self._size:
            raise ValueError(f"Data size ({len(pickled_data)} bytes) exceeds shared memory buffer size ({self._shm}).")
        self._shm.buf[:len(pickled_data)] = pickled_data

    def _load_data(self) -> List[Dict]:
        return pickle.loads(self._shm.buf)

    def _atomic_op(self, func, *args, **kwargs):
        with named_atomic_lock(self._name):
            return func(*args, **kwargs)

    def _insert_impl(self, new_item: Dict[str, Any]) -> None:
        data = self._load_data()
        data.append(new_item)
        self._dump_data(data)

    def _delete_impl(self, criteria: Dict[str, Any]) -> None:
        data = self._load_data()
        data = [item for item in data if not all(item.get(key) == value for key, value in criteria.items())]
        self._dump_data(data)

    def _search_impl(self, criteria: Dict[str, Any]) -> List[AttrDict]:
        data = self._load_data()
        return [AttrDict(item) for item in data if all(item.get(key) == value for key, value in criteria.items())]

    def insert(self, **kwargs) -> None:
        self._atomic_op(self._insert_impl, kwargs)

    def delete(self, **kwargs) -> None:
        self._atomic_op(self._delete_impl, kwargs)

    def search(self, **kwargs) -> List[AttrDict]:
        return self._atomic_op(self._search_impl, kwargs)

    def get_one(self, **criteria) -> AttrDict:
        data = self.search(**criteria)
        if len(data) == 1:
            return data[0]
        raise APIException(f'{self._name} entry not found or not unique: {criteria} len={len(data)}')

    def list_all(self, **criteria) -> List[AttrDict]:
        return self.search(**criteria)

    def reload(self, arr: List[Dict]) -> None:
        self._atomic_op(self._dump_data, arr)
######################################################################
class NamedPopen(subprocess.Popen):
    def __init__(self, args, *pargs, name=None, **kwargs):
        self.name = name
        if name and isinstance(args, (list, tuple)) and len(args) > 0:
            kwargs.setdefault("executable", args[0])
            args = [name] + list(args[1:])
        super().__init__(args, *pargs, **kwargs)

class ProcList:
    def __init__(self):
        self.pids = ShmListStore(name='pids', size=10*KiB)

    def wait_proc(self, uuid:str, cmd:List, tmout:int=0, redirect:bool=True, sinput:str=None, **kwargs)-> Generator:
        try:
            for p in self.pids.list_all(uuid=uuid):
                logger.warning(f'PROC: {uuid} {p} found, kill all!!')
                os.kill(p.pid, signal.SIGTERM)
                self.pids.delete(uuid=uuid, pid=p.pid)
        except Exception as e:
            logger.error(f'PROC: {uuid} KILL {type(e).__name__} {str(e)}')
        output = subprocess.STDOUT if redirect else subprocess.PIPE
        with NamedPopen(cmd, name=f'worker-{uuid}', stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=output, text=True, env=kwargs) as proc:
            try:
                self.pids.insert(uuid=uuid, pid=proc.pid, cmd=cmd)
                logger.info(f'PROC: {uuid} timeout={tmout} PID={proc.pid} {cmd} start!!!')
                if sinput is not None:
                    proc.stdin.write(sinput)
                proc.stdin.close()
                for line in proc.stdout:
                    yield line
                proc.wait()
                if proc.returncode == 0:
                    logger.info(f'PROC: {uuid} PID={proc.pid} {cmd} exit ok!!!')
                else:
                    msg = ''.join(proc.stderr if not redirect else [])
                    logger.warning(f'PROC: {uuid} PID={proc.pid} {cmd} exit error!!!')
                    raise APIException(f'PROC: {uuid} PID={proc.pid} {cmd[:2]} exit error={proc.returncode if proc.returncode > 0 else signal.Signals(-proc.returncode).name} {msg}')
            finally:
                proc.terminate() # Ensure termination if still running
                self.pids.delete(uuid=uuid, pid=proc.pid)

    def Run(self, uuid:str, cmd:List, tmout:int)->None:
        def run_thread(uuid:str, cmd:List, tmout:int):
            try:
                for line in self.wait_proc(uuid, cmd, tmout):
                    logger.info(line)
            except Exception as e:
                logger.error(f'{uuid} {cmd}: {type(e).__name__} {str(e)}')

        # Daemon threads automatically terminate when the main program exits.
        threading.Thread(target=run_thread, args=(uuid, cmd, tmout,), daemon=True).start()
        time.sleep(0.3)  # sleep for wait process startup

def getlist_without_key(arr:List, *keys)-> List:
    return [{k: v for k, v in dic.items() if k not in keys} for dic in arr]

def login_name(authorization:str)-> str:
    def decode_jwt(token:str)-> Dict:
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

def http_file_exists(url:str)->tuple[bool, int]:
    headers = { 'User-Agent': 'simplekvm gold'}
    response = requests.head(url, allow_redirects=True, headers=headers, verify=False, timeout=5)
    content_length = response.headers.get('Content-Length', '0')
    return response.status_code == requests.codes.ok, int(content_length)
    # response = requests.get(url, headers=headers)
    # response.text

def download_if_modified(url:str, local:str)-> Generator:
    logger.debug(f'download {url} -> {local}')
    headers = { 'User-Agent': 'simplekvm gold'}
    exists, size = http_file_exists(url)
    if not exists:
        raise APIException(f'{url} file not found')
    if os.path.exists(local) and file_size(local) == size:
        headers['If-Modified-Since'] = datetime.datetime.fromtimestamp(os.path.getmtime(local), datetime.UTC).strftime('%a, %d %b %Y %H:%M:%S GMT')
    response = requests.get(url, headers=headers, stream=True, verify=False)
    logger.debug(f'{url} {headers} status: {response.status_code}')
    if response.status_code == 200:
        downloaded_size = 0
        os.makedirs(os.path.dirname(local), exist_ok=True)
        with open(local, 'wb') as f:
            for chunk in response.iter_content(chunk_size=64*KiB):
                f.write(chunk)
                downloaded_size += len(chunk)
                yield f"{downloaded_size}\n"
    if response.status_code == 304 or response.status_code == 200:
        yield "Download complete."
    else:
        raise APIException(f'{url} status: {response.status_code}')

def file_load(fname:str)-> bytes:
    with open(fname, 'rb') as file:
        return file.read()

def file_size(fname:str)->int:
    return os.path.getsize(fname)

def file_save(filename: str, content: bytes) -> None:
    target_dir = os.path.dirname(os.path.abspath(filename))
    if os.path.isabs(filename):
        logger.debug(f"absolute dir {filename}, mkdir")
        os.makedirs(target_dir, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(dir=target_dir, prefix=".tmp_")
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(content)
            f.flush()
            os.fsync(f.fileno())        # Ensure data hits disk before rename
        os.replace(tmp_path, filename)  # Atomic rename; triggers IN_MOVED_TO in C
    except Exception:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)
        raise

def file_remove(fn:str)-> None:
    try:
        os.rename(fn, f'{fn}.remove')
    except OSError:
        pass

def return_ok(desc:str, **kwargs)->str:
    return json.dumps({'result':'OK','desc':desc, **kwargs}, default=str, ensure_ascii=False)

def return_err(code:int, name:str, desc:str)->str:
    return json.dumps({'result' : 'ERR', 'code': code,'name':name,'desc':desc}, default=str, ensure_ascii=False)

def deal_except(who:str, e:Exception) -> str:
    except_map = { libvirt.libvirtError: 996, APIException: 997 }
    code = except_map.get(type(e), 998)
    if code == 998:
        logger.exception(f'{code} {who}')
        return return_err(code, who, f'{type(e).__name__} {str(e)}')
    else:
        logger.error(f'{code} {who}: {type(e).__name__} {str(e)}')
        return return_err(code, who, str(e))

def secure_link(kvmhost:str, uuid:str, mykey:str, minutes:int)->str:
    epoch = round(time.time() + minutes*60)
    secure_link = f'{mykey}{epoch}{kvmhost}{uuid}'.encode('utf-8')
    shash = base64.urlsafe_b64encode(hashlib.md5(secure_link).digest()).decode('utf-8').rstrip('=')
    return base64.urlsafe_b64encode(f'{kvmhost}/{uuid}?k={shash}&e={epoch}'.encode('utf-8')).decode('utf-8').rstrip('=')

import etcd3gw, config
class EtcdConfig:
    update_proc = None;
    @classmethod
    def _get_client(cls):
        use_tls = bool(config.ETCD_CA or config.ETCD_CERT or config.ETCD_KEY)
        # logger.warning("ETCD3GW Ensure your etcd server v3.5 or newer (or running with --enable-grpc-gateway enabled on v3.4)")
        return etcd3gw.client(host=config.ETCD_SRV, port=config.ETCD_PORT, ca_cert=config.ETCD_CA, cert_key=config.ETCD_KEY, cert_cert=config.ETCD_CERT,
            protocol='https' if use_tls else 'http', timeout=30,
        )

    @classmethod
    def key2fname(cls, key: str, stage: str) -> str:
        fn = os.path.join(config.DATA_DIR, os.path.relpath(key, config.ETCD_PREFIX))
        logger.debug(f'{stage} {key} -> {fn}')
        return fn

    @classmethod
    def fname2key(cls, fname: str, stage: str) -> str:
        key = os.path.join(config.ETCD_PREFIX, os.path.relpath(fname, config.DATA_DIR))
        logger.debug(f'{stage} {fname} -> {key}')
        return key

    @classmethod
    def etcd_del(cls, fname: str) -> None:
        key = cls.fname2key(fname, 'ETCD DEL')
        try:
            etcd = cls._get_client()
            lock = etcd.lock(id=f'/locks/{key}', ttl=10)
            if lock.acquire():
                try:
                    deleted = etcd.delete_prefix(key)
                    logger.info(f'ETCD DEL({deleted}) {fname} -> {key}')
                finally:
                    lock.release()
            else:
                logger.warning('Failed to acquire etcd lock, another node is writing. Retrying in a moment.')
        except Exception as e:
            raise APIException(f'ETCD DEL {fname} -> {key} [{config.ETCD_SRV}:{config.ETCD_PORT} {type(e).__name__}: {e}]')

    @classmethod
    def etcd_save(cls, fname: str, val) -> None:
        key = cls.fname2key(fname, 'ETCD PUT')
        try:
            etcd = cls._get_client()
            lock = etcd.lock(id=f'/locks/{key}', ttl=10)
            if lock.acquire():
                try:
                    logger.info(f'ETCD PUT {fname} -> {key}')
                    etcd.put(key, val)
                finally:
                    lock.release()
            else:
                raise APIException('Failed to acquire etcd lock, another node is writing. Retrying in a moment.')
        except Exception as e:
            raise APIException(f'ETCD PUT {fname} -> {key} [{config.ETCD_SRV}:{config.ETCD_PORT} {type(e).__name__}: {e}]')

    @classmethod
    def cfg_updater_proc(cls, update_callback) -> None:
        while True:
            logger.warning('ETCD WATCH PREFIX PROCESS START')
            cancel_watch = None
            try:
                etcd = cls._get_client()
                _iter, cancel_watch = etcd.watch_prefix(config.ETCD_PREFIX)
                for event in _iter:
                    event_type = event.get('type', 'PUT')
                    kv = event.get('kv', {})
                    raw_key = kv.get('key', b'')
                    key_str = raw_key.decode('utf-8') if isinstance(raw_key, bytes) else raw_key
                    if event_type == 'PUT' and update_callback:
                        logger.info(f'ETCD WATCH PREFIX UPDATE {key_str}')
                        update_callback(cls.key2fname(key_str, 'ETCD WATCH PREFIX UPDATE'), kv.get('value', b''),)
                    elif event_type == 'DELETE' and update_callback:
                        logger.info(f'ETCD WATCH PREFIX DELETE {key_str}')
                        update_callback(cls.key2fname(key_str, 'ETCD WATCH PREFIX DELETE'), None,)
                    else:
                        logger.warning(f'ETCD WATCH PREFIX BYPASS callback={update_callback} {event}')
            except Exception as e:
                logger.error(f'ETCD WATCH PREFIX [{config.ETCD_SRV}:{config.ETCD_PORT} {type(e).__name__}: {str(e)}]')
            finally:
                if cancel_watch:
                    cancel_watch()
            logger.warning('ETCD WATCH PREFIX PROCESS QUIT, 60s RESTART')
            time.sleep(60)

    @classmethod
    def cfg_initupdate(cls, update_callback) -> None:
        etcd = cls._get_client()
        logger.warning(f'ETCD INIT SYNC START {datetime.datetime.now().isoformat()}')
        try:
            for value, meta in etcd.get_prefix(config.ETCD_PREFIX):
                raw_key = meta['key']
                key_str = raw_key.decode('utf-8') if isinstance(raw_key, bytes) else raw_key
                fname = cls.key2fname(key_str, 'ETCD INIT')
                file_save(fname, value)
        except Exception as e:
            raise APIException(f'ETCD INIT SYNC {type(e).__name__} {str(e)}')
        logger.warning(f'ETCD INIT SYNC END {datetime.datetime.now().isoformat()}')
        if cls.update_proc is not None and cls.update_proc.is_alive():
            logger.warning('ETCD WATCH PREFIX PROCESS EXISTS')
            return
        # cls.update_proc = multiprocessing.Process(target=cls.cfg_updater_proc, args=(update_callback,))
        cls.update_proc = threading.Thread(target=cls.cfg_updater_proc, args=(update_callback,))
        cls.update_proc.start()
        # logger.warning(f'ETCD WATCH PREFIX PROCESS pid={cls.update_proc.pid}')
        logger.warning(f'ETCD WATCH PREFIX PROCESS tid={cls.update_proc.native_id}')

conf_save = EtcdConfig.etcd_save if config.ETCD_PREFIX else file_save
meta_add = EtcdConfig.etcd_save if config.ETCD_PREFIX else file_save
meta_del = EtcdConfig.etcd_del  if config.ETCD_PREFIX else file_remove

def conf_backup_tgz()->io.BytesIO:
    file_obj = io.BytesIO()
    home_dir = os.path.expanduser("~")
    target_dirs = [ os.path.join(home_dir, ".pki/libvirt"), os.path.join(home_dir, ".ssh"), config.DATA_DIR, ]
    with tarfile.open(mode="w:gz", fileobj=file_obj) as tar:
        for base_dir in target_dirs:
            pattern = os.path.join(base_dir, "**")
            for fn in glob.glob(pattern, recursive=True):
                if os.path.isfile(fn):
                    arcname = os.path.relpath(fn, base_dir)
                    member = tar.gettarinfo(fn, arcname=arcname)
                    if member.name.startswith(config.BAK_PREFIX + config.SSH_PREFIX + config.PKI_PREFIX):
                        logger.debug(f'File backup {member.name}')
                        content = file_load(fn)
                        member.size = len(content)
                        tar.addfile(member, io.BytesIO(content))
    size = file_obj.tell()  # Get total byte size before seeking
    file_obj.seek(0)
    return file_obj, size

def conf_restore_tgz(file_obj:io.BytesIO)->tuple[int, int, list]:
    apply, total, skip = 0, 0, []
    home_dir = os.path.expanduser("~")
    try:
        with tarfile.open(fileobj=file_obj, mode='r:gz') as tar:
            for member in tar.getmembers():
                logger.debug(f'File {member.name}')
                if member.isreg():
                    total += 1
                    if member.name.startswith(config.BAK_PREFIX):
                        with tar.extractfile(member) as f:
                            logger.debug(f'File restore {member.name}')
                            conf_save(os.path.join(config.DATA_DIR, member.name), f.read())
                            apply += 1
                    elif member.name.startswith(config.SSH_PREFIX):
                        with tar.extractfile(member) as f:
                            logger.debug(f'File restore .ssh/{member.name}')
                            file_save(os.path.join(home_dir, '.ssh', member.name), f.read())
                            if member.name == "id_rsa":
                                os.chmod(os.path.join(home_dir, '.ssh', member.name), 0o600)
                            # os.chmod(file, member.mode & 0o777) # Mask out setuid/setgid/sticky bits
                            apply += 1
                    elif member.name.startswith(config.PKI_PREFIX):
                        with tar.extractfile(member) as f:
                            logger.debug(f'File restore .pki/libvirt/{member.name}')
                            file_save(os.path.join(home_dir, '.pki/libvirt', member.name), f.read())
                            apply += 1
                            if member.name == "clientkey.pem":
                                cmd = ("openssl", "rsa", "-in", os.path.join(home_dir, '.pki/libvirt', member.name), "-pubout", "-out", os.path.join(home_dir, 'pubkey.pem'))
                                try:
                                    msg = subprocess.check_output(cmd, text=True, stderr=subprocess.STDOUT)
                                    logger.info(f'gen jwt pubkey.pem {msg}')
                                except Exception as e:
                                    apply -= 1
                                    logger.error(f"gen jwt pubkey.pem {str(e)}")
                    else:
                        skip.append(member.name)
    except tarfile.ReadError as e:
        raise APIException(f'Invalid tarfile format {str(e)}')
    return total, apply, skip
