#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit
source venv-full/bin/activate &>/dev/null || true
# # apt -y install cython3 gcc-aarch64-linux-gnu gcc-14-aarch64-linux-gnu
# apt -y install libpython3-dev:arm64 libvirt-dev:arm64 libwebsockets-dev:arm64
log() { echo "$(tput setaf 141)$*$(tput sgr0)" >&2; }
SRC_DIR=${1:?$(echo "input source dir"; exit 1;)}
CURR_DIR="$(pwd)"
WEB_APP=(config database main meta template utils vmmanager vm_attach vm_create webutils)
C_APP_DIR=(api_auth console websockify proc_job)
[ -e "Makefile" ] || { log  "ERROR: 'Makefile' not found in '${CURR_DIR}'"; exit 1; }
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
    make -f Makefile INCFILE=${fn} clean
    make -f Makefile INCFILE=${fn}
done
make clean

fn=flask_app
log  "OK: build ${fn}"
cython -X language_level=3 ${fn}.py -o ${fn}.c
gcc -pipe -fPIC -shared `python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.x86_64
strip ${fn}.so.x86_64
chmod 644 ${fn}.so.x86_64
aarch64-linux-gnu-gcc -pipe -fPIC -shared `aarch64-linux-gnu-python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.aarch64
aarch64-linux-gnu-strip ${fn}.so.aarch64
chmod 644 ${fn}.so.aarch64
rm -f ${fn}.c

for fn in ${WEB_APP[@]}; do
    [ -e "${SRC_DIR}/${fn}.py" ] || { log  "ERROR: '${fn}' not found in '${SRC_DIR}'"; exit 1; }
    [ -h "${CURR_DIR}/${fn}.py" ] || { ln -s ${SRC_DIR}/${fn}.py; }
    log  "OK: build ${fn}"
    cython -X language_level=3 ${fn}.py -o ${fn}.c
    gcc -pipe -fPIC -shared `python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.x86_64
    strip ${fn}.so.x86_64
    chmod 644 ${fn}.so.x86_64
    aarch64-linux-gnu-gcc -pipe -fPIC -shared `aarch64-linux-gnu-python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.aarch64
    aarch64-linux-gnu-strip ${fn}.so.aarch64
    chmod 644 ${fn}.so.aarch64
    rm -f ${fn}.c
done

# cython -X language_level=3 --embed console.py -o console.c
# apt -y install libpython3.13 # runtime embed
# apt -y install libpython3.13-dev:amd64
# gcc $(python3-config --includes) console.c $(python3-config --embed --libs) -o console
target=/home/johnyin/disk/myvm/cloud-tpl/docker-images/simplekvm
log  "delete ${target}-amd64/docker/app"
sudo rm -fr ${target}-amd64/docker/app
log  "copy file"
sudo mkdir -p ${target}-amd64/docker/app
for fn in *.x86_64; do
    [ -f "${fn}" ] && {
        log  "OK: x86_64 copy ${fn%.x86_64}";
        sudo cp ${fn} ${target}-amd64/docker/app/${fn%.x86_64};
    }
done
log  "delete ${target}-arm64/docker/app"
sudo rm -fr ${target}-arm64/docker/app
log  "copy file"
sudo mkdir -p ${target}-arm64/docker/app
for fn in *.aarch64; do
    [ -f "${fn}" ] && {
        log  "OK: aarch64 copy ${fn%.aarch64}";
        sudo cp ${fn} ${target}-arm64/docker/app/${fn%.aarch64};
    }
done
log  "ALL DONE"
