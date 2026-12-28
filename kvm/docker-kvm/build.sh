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
WEB_APP=(config database main meta template utils vmmanager vm_attach vm_create webutils)
C_APP_DIR=(api_auth console websockify libvirt_domain proc_job)
[ -e "Makefile" ] || { log  "ERROR: 'Makefile' not found in '${CURR_DIR}'"; exit 1; }
[ -e "python.make" ] || { log  "ERROR: 'python.make' not found in '${CURR_DIR}'"; exit 1; }
[ -e "flask_app.py" ] || { log  "ERROR: 'flask_app.py' not found in '${CURR_DIR}'"; exit 1; }
for app in ${C_APP_DIR[@]}; do
    [ -d "${SRC_DIR}/${app}" ] || { log  "ERROR: '${app}' not found in '${SRC_DIR}'"; exit 1; }
    for fn in "${SRC_DIR}/${app}"/*.c "${SRC_DIR}/${app}"/*.h "${SRC_DIR}/${app}"/make*; do
        [ -f "${fn}" ] && [ ! -L "${fn}" ] || continue
        [ -h "${CURR_DIR}/${fn##*/}" ] || { ln -s ${fn}; }
        log  "OK: found ${app}: ${fn##*/}"
    done
done
for fn in make.*; do
    make -j$(nproc) -f Makefile INCFILE=${fn} clean
    make -j$(nproc) -f Makefile INCFILE=${fn}
done
make -j$(nproc) clean

for fn in ${WEB_APP[@]}; do
    [ -e "${SRC_DIR}/${fn}.py" ] || { log  "ERROR: '${fn}' not found in '${SRC_DIR}'"; exit 1; }
    [ -h "${CURR_DIR}/${fn}.py" ] || { ln -s ${SRC_DIR}/${fn}.py; }
done
log  "OK: build webapp x86"
make -j$(nproc) -f python.make clean
make -j$(nproc) -f python.make
log  "OK: build webapp arm"
make -j$(nproc) -f python.make CROSS_COMPILE=aarch64-linux-gnu- clean
make -j$(nproc) -f python.make CROSS_COMPILE=aarch64-linux-gnu-
# cython -X language_level=3 --embed console.py -o console.c
# apt -y install libpython3.13 # runtime embed
# apt -y install libpython3.13-dev:amd64
# gcc $(python3-config --includes) console.c $(python3-config --embed --libs) -o console
target=${DIRNAME}/app-amd64
log  "delete ${target}"
rm -fr ${target} && mkdir -p ${target}
log  "copy file"
for fn in *.x86_64; do
    [ -f "${fn}" ] && {
        log  "OK: x86_64 copy ${fn%.x86_64}";
        mv ${fn} ${target}/${fn%.x86_64};
    }
done
target=${DIRNAME}/app-arm64
log  "delete ${target}"
rm -fr ${target} && mkdir -p ${target}
log  "copy file"
for fn in *.aarch64; do
    [ -f "${fn}" ] && {
        log  "OK: aarch64 copy ${fn%.aarch64}";
        mv ${fn} ${target}/${fn%.aarch64};
    }
done
log  "ALL DONE"
