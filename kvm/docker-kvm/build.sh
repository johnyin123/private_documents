#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit
readonly DIRNAME="$(readlink -f "$(dirname "$0")")"
source venv-full/bin/activate &>/dev/null || true
# apt -y install cython3 gcc-aarch64-linux-gnu gcc-14-aarch64-linux-gnu
# apt -y install libpython3-dev:arm64 libvirt-dev:arm64
# apt -y install libc6:arm64 libvirt-dev:arm64 libxml2-dev:arm64 libcap-dev:arm64

log() { echo "$(tput setaf 141)$*$(tput sgr0)" >&2; }
SRC_DIR=${1:?$(echo "input source dir"; exit 1;)}
CURR_DIR="$(pwd)"
WEB_APP=(flask_app.py config.py database.py main.py meta.py template.py utils.py vmmanager.py vm_attach.py vm_create.py vm_clone.py vm_migrate.py vm_detach.py vm_delete.py vm_domxml.py vm_display.py vm_start.py vm_modify.py vm_list.py vm_ctrl_url.py websocket_pre.py virt_oper.py webutils.py)
C_APP_DIR=(api_auth console proc_job libvirt_domain websockify)
C_APP_BIN=(api_auth console proc_job libvirt_domain.so wstunl)
[ -e "Makefile" ] || { log "ERROR: 'Makefile' not found in '${CURR_DIR}'"; exit 1; }
[ -e "python.make" ] || { log "ERROR: 'python.make' not found in '${CURR_DIR}'"; exit 1; }
[ -e "flask_app.py" ] || { log "ERROR: 'flask_app.py' not found in '${CURR_DIR}'"; exit 1; }
for app in ${C_APP_DIR[@]}; do
    [ -d "${SRC_DIR}/${app}" ] || { log "ERROR: '${app}' not found in '${SRC_DIR}'"; exit 1; }
    for fn in "${SRC_DIR}/${app}"/*.c "${SRC_DIR}/${app}"/*.h "${SRC_DIR}/${app}"/make*; do
        [ -f "${fn}" ] && [ ! -L "${fn}" ] || continue
        [ -h "${CURR_DIR}/${fn##*/}" ] || { ln -s ${fn}; }
        log "OK: found ${app}: ${fn##*/}"
    done
done
for fn in ${WEB_APP[@]}; do
    [ -h "${CURR_DIR}/${fn}" ] && { log "OK: found ${fn}"; continue; }
    [ -e "${SRC_DIR}/${fn}" ] || { log "ERROR: '${fn}' not found in '${SRC_DIR}'"; exit 1; }
    ln -s ${SRC_DIR}/${fn}
    log "OK: found ${fn}"
done
for arch in x86_64 aarch64; do
    unset CROSS_COMPILE target
    case "${arch}" in
      ########################################
      aarch64)
            export CROSS_COMPILE=aarch64-linux-gnu-;
            export target=${DIRNAME}/app-${arch};
            ;;
      x86_64)
            export CROSS_COMPILE=x86_64-linux-gnu-;
            export target=${DIRNAME}/app-${arch};
            ;;
    esac
    make -j$(nproc) -f Makefile INCFILE=make.virt_domain.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.virt_domain.${arch}
    make -j$(nproc) -f Makefile INCFILE=make.console.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.console.${arch}
    make -j$(nproc) -f Makefile INCFILE=make.wstunl.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.wstunl.${arch}
    make -j$(nproc) -f Makefile INCFILE=make.api_auth.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.api_auth.${arch}
    make -j$(nproc) -f Makefile INCFILE=make.proc_job.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.proc_job.${arch}
    log "OK: build webapp ${arch}"
    make -j$(nproc) -f python.make clean
    make -j$(nproc) -f python.make
    log "delete ${target}"
    rm -fr ${target} && mkdir -p ${target}
    log "copy file"
    for fn in ${WEB_APP[@]}; do
        log "OK: copy ${fn%???}.so";
        mv ${fn%???}.so ${target}/${fn%???}.so;
    done
    for fn in ${C_APP_BIN[@]}; do
        log "OK: copy ${fn}";
        mv ${fn} ${target}/${fn}
    done
    log "clean ${arch}"
    make -j$(nproc) -f Makefile INCFILE=make.virt_domain.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.console.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.wstunl.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.api_auth.${arch} clean
    make -j$(nproc) -f Makefile INCFILE=make.proc_job.${arch} clean
    make -j$(nproc) -f python.make clean
done
log "ALL DONE"
