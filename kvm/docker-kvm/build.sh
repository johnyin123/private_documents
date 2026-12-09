#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit
source venv-full/bin/activate
# # apt -y install cython3
# apt -y install libpython3-dev:arm64 libvirt-dev:arm64 libwebsockets-dev:arm64

simplekvm_app=(config database flask_app main meta template utils vmmanager)
for fn in ${simplekvm_app[@]}; do
    cython -X language_level=3 ${fn}.py -o ${fn}.c
    gcc -fPIC -shared `python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so
    strip ${fn}.so
    chmod 644 ${fn}.so
done

# cython -X language_level=3 --embed console.py -o console.c
# apt -y install libpython3.13 # runtime embed
# apt -y install libpython3.13-dev:amd64
# gcc $(python3-config --includes) console.c $(python3-config --embed --libs) -o console
echo "copy file to /home/johnyin/disk/myvm/cloud-tpl/newkvm/simplekvm-amd64/docker/app/"
target=/home/johnyin/disk/myvm/cloud-tpl/docker-images/simplekvm-amd64
for fn in ${simplekvm_app[@]}; do
    sudo cp $fn.so ${target}/docker/app/
done

for fn in ${simplekvm_app[@]}; do
    aarch64-linux-gnu-gcc -fPIC -shared `aarch64-linux-gnu-python3-config --cflags --ldflags` ${fn}.c -o ${fn}.so
    aarch64-linux-gnu-strip ${fn}.so
    chmod 644 ${fn}.so
done
echo "copy file to /home/johnyin/disk/myvm/cloud-tpl/newkvm/simplekvm-arm64/docker/app/"
target=/home/johnyin/disk/myvm/cloud-tpl/docker-images/simplekvm-arm64
for fn in ${simplekvm_app[@]}; do
    sudo cp $fn.so ${target}/docker/app/
done
