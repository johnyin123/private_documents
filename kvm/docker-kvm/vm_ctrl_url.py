# -*- coding: utf-8 -*-
import flask, logging, datetime
import config, utils
from database import get_host
logger = logging.getLogger(__name__)

def ctrl_url(hostname:str, uuid:str):
    try:
        epoch = flask.request.args.get("epoch", default=0, type=int)
        if epoch <= 0:
            raise utils.APIException(f'epoch {epoch} error for {uuid}') 
        host = get_host().get_one(name=hostname)
        tmout = int((epoch - datetime.datetime.now().timestamp()) // 60)
        access_tok = utils.secure_link(host.get('name'), uuid, config.CTRL_KEY, tmout)
        return utils.return_ok('ctrl ui', uuid=uuid, url=config.USER_PANEL, token=access_tok, expire=f'{datetime.datetime.fromtimestamp(int(epoch))}')
    except Exception as e:
        return utils.deal_except("ctrl_url", e), 400
