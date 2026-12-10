#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit
source venv-full/bin/activate
# # apt -y install cython3
# apt -y install libpython3-dev:arm64 libvirt-dev:arm64 libwebsockets-dev:arm64

SRC_DIR=${1:?$(echo "input source dir"; exit 1;)}
CURR_DIR="$(pwd)"
WEB_APP=(config database main meta template utils vmmanager)
C_APP_DIR=(api_auth console websockify)
[ -e "Makefile" ] || { echo "ERROR: 'Makefile' not found in '${CURR_DIR}'"; exit 1; }
[ -e "flask_app.py" ] || { echo "ERROR: 'flask_app.py' not found in '${CURR_DIR}'"; exit 1; }
for app in ${C_APP_DIR[@]}; do
    [ -d "${SRC_DIR}/${app}" ] || { echo "ERROR: '${app}' not found in '${SRC_DIR}'"; exit 1; }
    for fn in "${SRC_DIR}/${app}"/*; do
        [ -h "${CURR_DIR}/${fn##*/}" ] || { ln -s ${fn}; }
        echo "OK: found ${app}: ${fn##*/}"
    done
done
for fn in make.*; do
    make -f Makefile INCFILE=${fn} clean
    make -f Makefile INCFILE=${fn}
done
make clean

fn=flask_app
echo "OK: build ${fn}"
cython -X language_level=3 ${fn}.py -o ${fn}.c
gcc -fPIC -shared `python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.x86_64
strip ${fn}.so.x86_64
chmod 644 ${fn}.so.x86_64
aarch64-linux-gnu-gcc -fPIC -shared `aarch64-linux-gnu-python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.aarch64
aarch64-linux-gnu-strip ${fn}.so.aarch64
chmod 644 ${fn}.so.aarch64

for fn in ${WEB_APP[@]}; do
    [ -e "${SRC_DIR}/${fn}.py" ] || { echo "ERROR: '${fn}' not found in '${SRC_DIR}'"; exit 1; }
    [ -h "${CURR_DIR}/${fn}.py" ] || { ln -s ${SRC_DIR}/${fn}.py; }
    echo "OK: build ${fn}"
    cython -X language_level=3 ${fn}.py -o ${fn}.c
    gcc -fPIC -shared `python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.x86_64
    strip ${fn}.so.x86_64
    chmod 644 ${fn}.so.x86_64
    aarch64-linux-gnu-gcc -fPIC -shared `aarch64-linux-gnu-python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so.aarch64
    aarch64-linux-gnu-strip ${fn}.so.aarch64
    chmod 644 ${fn}.so.aarch64
done

# cython -X language_level=3 --embed console.py -o console.c
# apt -y install libpython3.13 # runtime embed
# apt -y install libpython3.13-dev:amd64
# gcc $(python3-config --includes) console.c $(python3-config --embed --libs) -o console
echo "copy file"
target=/home/johnyin/disk/myvm/cloud-tpl/docker-images/simplekvm
sudo rm -fvr ${target}-amd64/docker/app
sudo mkdir -p ${target}-amd64/docker/app
for fn in *.x86_64; do
    [ -f "${fn}" ] && {
        echo "OK: x86_64 copy ${fn%.x86_64}"; 
        sudo cp ${fn} ${target}-amd64/docker/app/${fn%.x86_64};
    }
done
sudo rm -fvr ${target}-arm64/docker/app
sudo mkdir -p ${target}-arm64/docker/app
for fn in *.aarch64; do
    [ -f "${fn}" ] && {
        echo "OK: aarch64 copy ${fn%.aarch64}"; 
        sudo cp ${fn} ${target}-arm64/docker/app/${fn%.aarch64};
    }
done
echo "ALL DONE"

