# -*- coding: utf-8 -*-
import pycdlib, io, os, utils, config, template, logging
logger = logging.getLogger(__name__)

def del_metafiles(uuid)->None:
    logger.info(f'Delete meta {uuid}')
    utils.meta_del(os.path.join(config.DIR_CIDATA, uuid))

def gen_metafiles(**kwargs)->None:
    iso = pycdlib.PyCdlib()
    iso.new(interchange_level=4, vol_ident='cidata')
    output = os.path.join(config.DIR_CIDATA, kwargs["vm_uuid"])
    for file in template.tpl_list(config.DIR_META):
        meta_str = template.MetaDataTemplate(file).render(**kwargs)
        utils.meta_add(os.path.join(output, file), meta_str.encode('utf-8'))
        iso.add_fp(io.BytesIO(meta_str.encode('utf-8')), len(meta_str), f'/{file}')
    # iso.write(os.path.join(output, 'cidata.iso'))
    outiso = io.BytesIO()
    iso.write_fp(outiso)
    logger.info(f'Add meta {kwargs["vm_uuid"]}')
    utils.meta_add(os.path.join(output, 'cidata.iso'), outiso.getvalue())
    iso.close()
