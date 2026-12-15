#!/usr/bin/env -S python3 -B
# -*- coding: utf-8 -*-

import logging, os
from typing import Iterable, Optional, Set, Tuple, Union, Dict
logging.basicConfig(encoding='utf-8', level=logging.INFO, format='[%(funcName)s@%(filename)s(%(lineno)d)]%(name)s %(levelname)s: %(message)s')
logging.getLogger().setLevel(level=os.getenv('LOG', 'INFO').upper())
logger = logging.getLogger(__name__)

from template import get_variables, tpl_list
from config import RESERVED_KEYWORD

logger.info(f'reserved_keyword:')
logger.info(f'{RESERVED_KEYWORD}')
varset = set()
for file in tpl_list('domains'):
    varset.update(get_variables('domains', file))
meta_varset=set()
for file in tpl_list('meta'):
    meta_varset.update(get_variables('meta', file))
varset.update(meta_varset)
logger.info(f'create vm {varset}')
logger.info(f'meta {meta_varset}')

for file in tpl_list('devices'):
    dev_varset = get_variables('devices', file)
    varset.update(dev_varset)
    logger.info(f'{file} {dev_varset}')

logger.info(f'ALL {varset}')
