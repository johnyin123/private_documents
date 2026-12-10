#!/bin/echo Warnning, this library must only be sourced!
# shellcheck disable=SC2086 disable=SC2155

# TO BE SOURCED ONLY ONCE:
if [ -z ${__debian__inc+x} ]; then
    __debian__inc=1
else
    return 0
fi
# Disable unicode.
LC_ALL=C
LANG=C

#set -o pipefail  # trace ERR through pipes,only available on Bash
set -o errtrace  # trace ERR through 'time command' and other functions
set -o nounset   ## set -u : exit the script if you try to use an uninitialised variable
set -o errexit   ## set -e : exit the script if any statement returns a non-true return value

VERSION+=("b40173d8[2026-12-10T08:06:53+08:00]:os_debian_init.sh")
# liveos: debian_build /tmp/rootfs "" "linux-image-${INST_ARCH:-amd64},live-boot,systemd-sysv"
# docker: debian_build /tmp/rootfs /tmp/cache "systemd-container,..."
# INST_ARCH=amd64
# DEBIAN_VERSION=buster
# REPO=http://mirrors.163.com/debian
# HOSTNAME=deb-tpl
# NAME_SERVER=114.114.114.114
# PASSWORD=password
debian_build() {
    local root_dir=$1
    local cache_dir=${2:-}
    local include_pkg="tzdata,busybox${3:+,${3}}" #locales,whiptail,
    [ -d "${root_dir}" ] || mkdir -p ${root_dir}
    debootstrap --verbose ${cache_dir:+--cache-dir=${cache_dir}} --no-check-gpg --arch ${INST_ARCH:-amd64} --variant=minbase --include=${include_pkg} --foreign ${DEBIAN_VERSION:-buster} ${root_dir} ${REPO:-http://mirrors.163.com/debian}

    [ ${INST_ARCH:-amd64} = "arm64" ] && {
        [ -e "/usr/bin/qemu-aarch64-static" ] || { echo "Need: apt install qemu-user-static"; return 1; }
        cp /usr/bin/qemu-aarch64-static ${root_dir}/usr/bin/
    }
    # fix some package error: Name or service not known
    cat /etc/hosts > ${root_dir}/etc/hosts
    LC_ALL=C LANGUAGE=C LANG=C chroot ${root_dir} /bin/bash <<EOSHELL
    /debootstrap/debootstrap --second-stage
    echo ${HOSTNAME:-} > /etc/hostname
    cat <<RC_EOF > /etc/rc.local
#!/bin/sh -e
echo 'rc.local ok' && exit 0
RC_EOF
    chmod 755 /etc/rc.local
    echo "${NAME_SERVER:+nameserver ${NAME_SERVER}}" > /etc/resolv.conf
    ${PASSWORD:+debian_chpasswd root ${PASSWORD}}
    debian_apt_init
    # # debian_locale_init
    debian_limits_init
    # # debian_sysctl_init
    debian_bash_init root
    debian_minimum_init
    cat << EOF > /etc/hosts
127.0.0.1       localhost ${HOSTNAME:-deb-tpl}
EOF
EOSHELL
    return 0
}

# LC_ALL=C LANGUAGE=C LANG=C chroot ${root_dir} /bin/bash <<EOSHELL
#     debian_autologin_root
# EOSHELL
# ssh user@host << EOF
#     $(typeset -f debian_autologin_root)
#     debian_autologin_root
# EOF
# ftp.cn.debian.org/mirrors.163.com/mirrors.aliyun.com
debian_apt_init() {
    eval $(grep -E "^VERSION_CODENAME=" /etc/os-release)
    local ver=${VERSION_CODENAME}
    local nonfree=non-free
    echo 'Acquire::http::User-Agent "debian dler";' >> /etc/apt/apt.conf
    echo 'APT::Get::Update::SourceListWarnings "false";' >> /etc/apt/apt.conf
    echo '#Acquire::http::Proxy "http://proxy_srv:port";' >> /etc/apt/apt.conf
    echo '#Acquire::https::Proxy "https://u:p@srv:port";'>> /etc/apt/apt.conf
    # echo 'APT::Install-Recommends "0";'> /etc/apt/apt.conf.d/71-no-recommends
    echo 'APT::Install-Suggests "0";'> /etc/apt/apt.conf.d/72-no-suggests
    echo 'Acquire { https::Verify-Peer false }' > /etc/apt/apt.conf.d/99verify-peer.conf
    # see bullseye release notes
    case "${ver}" in
        buster)
            echo "deb https://mirrors.aliyun.com/debian-security ${ver}/updates main contrib non-free"  >> /etc/apt/sources.list
            ;;
        bullseye)
            echo "deb https://mirrors.aliyun.com/debian-security ${ver}-security main contrib"  >> /etc/apt/sources.list
            ;;
        bookworm | *)
            nonfree="non-free non-free-firmware"
            echo "deb https://mirrors.aliyun.com/debian-security ${ver}-security main contrib non-free-firmware"  >> /etc/apt/sources.list
            ;;
    esac
    cat > /etc/apt/sources.list << EOF
deb https://mirrors.aliyun.com/debian ${ver} main contrib ${nonfree}
deb https://mirrors.aliyun.com/debian ${ver}-proposed-updates main contrib ${nonfree}
deb https://mirrors.aliyun.com/debian ${ver}-backports main contrib ${nonfree}
EOF
    cat > /etc/apt/sources.list.d/multimedia.list <<EOF
# # apt -y -oAcquire::http::User-Agent=dler --no-install-recommends -oAcquire::AllowInsecureRepositories=true update 2>/dev/null || true
# # apt -y -oAcquire::http::User-Agent=dler --no-install-recommends --allow-unauthenticated install deb-multimedia-keyring 2>/dev/null|| true
# deb [trusted=yes] https://mirrors.aliyun.com/debian-multimedia ${ver} main non-free
# deb [trusted=yes] https://mirrors.aliyun.com/debian-multimedia ${ver}-backports main
EOF
}
export -f debian_apt_init

debian_grub_init() {
    echo "generate grub config"
    cat /etc/default/grub > /etc/default/grub.orig
    cat << 'EOF' > /etc/default/grub
GRUB_DEFAULT=0
GRUB_TIMEOUT=5
GRUB_DISTRIBUTOR=`lsb_release -i -s 2> /dev/null || echo Debian`
GRUB_CMDLINE_LINUX_DEFAULT="console=ttyS0,115200n8 console=tty1 net.ifnames=0 biosdevname=0 selinux=0"
GRUB_CMDLINE_LINUX=""
EOF
    mkdir -p /etc/default/grub.d || true
    systemctl enable getty@tty1.service || true
    echo 'GRUB_CMDLINE_LINUX_DEFAULT="$GRUB_CMDLINE_LINUX_DEFAULT apparmor=0"' | tee /etc/default/grub.d/apparmor.cfg
    echo "need run: update-grub"
    echo "cat /sys/module/apparmor/parameters/enabled"
    echo "enable apparmor: apparmor=1 security=apparmor"
}
export -f debian_grub_init

debian_limits_init() {
    #set the file limit
    cat > /etc/security/limits.d/tun.conf << EOF
*           soft   nofile       102400
*           hard   nofile       102400
EOF
    echo "export TMOUT=900" > /etc/profile.d/tmout.sh
    cat <<EOF >/etc/profile.d/hisfile.sh
export readonly HISTCONTROL=ignoredups:erasedups
export readonly HISTSIZE=100000
export readonly HISTFILESIZE=100000
shopt -s histappend
EOF
    chmod 644 /etc/profile.d/tmout.sh /etc/profile.d/hisfile.sh
}
export -f debian_limits_init

debian_sysctl_init() {
    # net.ipv4.ip_local_port_range = 1024 65531
    # net.ipv4.tcp_fin_timeout = 10
    # # (65531-1024)/10 = 6450 sockets per second.
    command -v "sysctl" &> /dev/null || {
        echo "need install procps"
        DEBIAN_FRONTEND=noninteractive apt ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }update || true
        DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install procps
    }
    cat /etc/sysctl.conf > /etc/sysctl.conf.bak 2>/dev/null || true
    cat << EOF > /etc/sysctl.conf
net.ipv4.ping_group_range = 0 2147483647
net.core.rmem_max = 134217728 
net.core.wmem_max = 134217728 
net.core.netdev_max_backlog = 250000
net.core.somaxconn = 65535
net.core.wmem_default = 16777216
net.ipv4.ip_unprivileged_port_start = 1024
net.ipv4.ip_local_port_range = 1024 65531
net.ipv4.tcp_fin_timeout = 10
net.ipv4.tcp_keepalive_time = 1200
net.ipv4.tcp_max_orphans = 3276800
net.ipv4.tcp_max_syn_backlog = 262144
net.ipv4.tcp_no_metrics_save=1
net.ipv4.tcp_rmem = 4096 87380 16777216
net.ipv4.tcp_wmem = 4096 65536 16777216
net.ipv4.tcp_syn_retries = 1
net.ipv4.tcp_synack_retries = 1
net.ipv4.tcp_syncookies = 0
net.ipv4.tcp_timestamps = 0
#net.ipv4.tcp_tw_recycle = 0
net.ipv4.tcp_tw_reuse = 0
net.ipv4.ip_forward = 1
net.netfilter.nf_conntrack_max = 262144
EOF
# Memory usage: Each tracked connection consumes roughly 350 bytes of non-swappable kernel memory. Increasing nf_conntrack_max to 262144 reserves about ~92 MB of RAM
    mkdir -p /etc/sysctl.d
    cat << EOF > /etc/sysctl.d/90-bbr.conf
net.core.default_qdisc=fq
net.ipv4.tcp_congestion_control=bbr
EOF
    cat << EOF > /etc/sysctl.d/90-perf.conf
kernel.sched_autogroup_enabled = 0
vm.min_free_kbytes = 131072
vm.dirty_ratio = 60
EOF
    [ -f "/etc/sysctl.d/99-sysctl.conf" ] || ln -s /etc/sysctl.conf /etc/sysctl.d/99-sysctl.conf
}
export -f debian_sysctl_init

debian_sshd_regenkey() {
  # Remove ssh host keys
  rm -f /etc/ssh/ssh_host_*
  systemctl stop sshd

  # Regenerate ssh host keys
  # dpkg-reconfigure openssh-server
  ssh-keygen -q -t rsa -N "" -f /etc/ssh/ssh_host_rsa_key
  ssh-keygen -q -t dsa -N "" -f /etc/ssh/ssh_host_dsa_key
  ssh-keygen -q -t ecdsa -N "" -f /etc/ssh/ssh_host_ecdsa_key
  ssh-keygen -q -t ed25519 -N "" -f /etc/ssh/ssh_host_ed25519_key
  systemctl start sshd
}
export -f debian_sshd_regenkey

debian_sshd_init() {
    command -v "sshd" &> /dev/null || {
        DEBIAN_FRONTEND=noninteractive apt ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }update || true
        DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install openssh-server
    }
    # dpkg-reconfigure -f noninteractive openssh-server
    sed --quiet -i.orig -E \
        -e '/^\s*(UseDNS|MaxAuthTries|GSSAPIAuthentication|Port|Ciphers|MACs|PermitRootLogin|TrustedUserCAKeys|MaxStartups|LoginGraceTime).*/!p' \
        -e '$aUseDNS no' \
        -e '$aMaxAuthTries 3' \
        -e '$aGSSAPIAuthentication no' \
        -e '$aPort 60022' \
        -e '$aCiphers aes256-ctr,aes192-ctr,aes128-ctr' \
        -e '$aMACs hmac-sha1' \
        -e '$aPermitRootLogin without-password' \
        -e '$aTrustedUserCAKeys /etc/ssh/myca.pub' \
        -e '$aMaxStartups 10' \
        -e '$aLoginGraceTime 10m' \
        /etc/ssh/sshd_config
    cat <<EOF >/etc/ssh/myca.pub
ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAABAQDKxdriiCqbzlKWZgW5JGF6yJnSyVtubEAW17mok2zsQ7al2cRYgGjJ5iFSvZHzz3at7QpNpRkafauH/DfrZz3yGKkUIbOb0UavCH5aelNduXaBt7dY2ORHibOsSvTXAifGwtLY67W4VyU/RBnCC7x3HxUB6BQF6qwzCGwry/lrBD6FZzt7tLjfxcbLhsnzqOG2y76n4H54RrooGn1iXHBDBXfvMR7noZKbzXAUQyOx9m07CqhnpgpMlGFL7shUdlFPNLPZf5JLsEs90h3d885OWRx9Kp+O05W2gPg4kUhGeqO6IY09EPOcTupw77PRHoWOg4xNcqEQN2v2C1lr09Y9 root@yinzh
EOF
    chmod 0644 /etc/ssh/myca.pub
    # root login only prikey "PermitRootLogin without-password"
    cat <<"EOF" > /etc/ssh/sshrc
logger -i -t ssh "$(date '+%Y%m%d%H%M%S') $USER $SSH_CONNECTION"
EOF
    [ ! -d /root/.ssh ] && mkdir -m0700 /root/.ssh
    cat <<EOF >/root/.ssh/authorized_keys
ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAABAQDKxdriiCqbzlKWZgW5JGF6yJnSyVtubEAW17mok2zsQ7al2cRYgGjJ5iFSvZHzz3at7QpNpRkafauH/DfrZz3yGKkUIbOb0UavCH5aelNduXaBt7dY2ORHibOsSvTXAifGwtLY67W4VyU/RBnCC7x3HxUB6BQF6qwzCGwry/lrBD6FZzt7tLjfxcbLhsnzqOG2y76n4H54RrooGn1iXHBDBXfvMR7noZKbzXAUQyOx9m07CqhnpgpMlGFL7shUdlFPNLPZf5JLsEs90h3d885OWRx9Kp+O05W2gPg4kUhGeqO6IY09EPOcTupw77PRHoWOg4xNcqEQN2v2C1lr09Y9 root@yinzh
EOF
    chmod 0600 /root/.ssh/authorized_keys
    # ssh tap device no create, when ControlMaster !!!!
    cat <<EOF >/root/.ssh/config
StrictHostKeyChecking=no
UserKnownHostsFile=/dev/null
ControlMaster auto
ControlPath  ~/.ssh/%r@%h:%p
ControlPersist 600
Host github.com
    Port 22
    # HostName 10.31.90.3
    # User root
    # IdentityFile ~/.ssh/id_rsa

Host 192.168.168.254
    Port 60022
    PubkeyAcceptedAlgorithms +ssh-rsa
    HostKeyAlgorithms +ssh-rsa

Host 192.168.168.101
    Port 22
    MACs=+hmac-sha2-512,hmac-sha2-256

Host 192.168.1.2
    ProxyCommand=/etc/ns-v2ray/wstunnel client --http-upgrade-path-prefix /api/ws_term --local-to-remote stdio://127.0.0.1:%p --http-headers 'Host:microsoft.com' wss://%h:443
EOF
    chmod 0600 /root/.ssh/config

    eval $(grep -E "^VERSION_CODENAME=" /etc/os-release)
    [ "${VERSION_CODENAME}" == "trixie" ] || {
        cat <<EOF > /etc/systemd/system/ssh-host-key-gen.service
[Unit]
Before=ssh.service

[Service]
Type=oneshot
ExecStart=/usr/bin/ssh-keygen -A
ExecStartPost=/bin/rm -f /etc/systemd/system/ssh-host-key-gen.service /etc/systemd/system/multi-user.target.wants/ssh-host-key-gen.service

[Install]
WantedBy=multi-user.target
EOF
        ln -s  /etc/systemd/system/ssh-host-key-gen.service /etc/systemd/system/multi-user.target.wants/ssh-host-key-gen.service || true
    }
}
export -f debian_sshd_init

debian_zswap_init() {
    local size_mb=$1
    echo 'can choose systemd-zram-generator'
    echo 'apt -y install zram-tools'
    cat<<EOF > /etc/default/zramswap
ZRAM_DEV=/dev/zram0
# Compression algorithm selection
# speed: lz4 > zstd > lzo compression: zstd > lzo > lz4
ALGO=lzo

# Specifies a static amount of RAM in MiB
SIZE=${size_mb}MiB

# Specifies the priority for the swap devices, see swapon(2)
# This should probably be higher than hdd/ssd swaps.
PRIORITY=100
EOF
    cat<<'EOF' >/lib/systemd/system/zramswap.service
[Unit]
Description=Linux zramswap setup
[Service]
Environment=ALGO=lzo
Environment=SIZE=256MiB
Environment=ZRAM_DEV=/dev/zram0
Environment=PRIORITY=100
EnvironmentFile=-/etc/default/zramswap
ExecStartPre=-/sbin/modprobe zram
ExecStart=/sbin/zramctl ${ZRAM_DEV}
ExecStart=/sbin/zramctl -a "${ALGO}" -s "${SIZE}" ${ZRAM_DEV}
ExecStart=/sbin/mkswap ${ZRAM_DEV}
ExecStart=/sbin/swapon -p "${PRIORITY}" ${ZRAM_DEV}
ExecStop=/sbin/swapoff ${ZRAM_DEV}
ExecStop=/sbin/zramctl -r ${ZRAM_DEV}
Type=oneshot
RemainAfterExit=true
[Install]
WantedBy=multi-user.target
EOF
}
export -f debian_zswap_init

debian_zswap_init1() {
    local size_mb=$1
    cat<<EOF > /etc/default/zramswap
# Compression algorithm selection
# speed: lz4 > zstd > lzo compression: zstd > lzo > lz4
#ALGO=lz4

# Specifies the amount of RAM that should be used for zram
#PERCENT=50

# Specifies a static amount of RAM in MiB
SIZE=${size_mb}

# Specifies the priority for the swap devices, see swapon(2)
# This should probably be higher than hdd/ssd swaps.
#PRIORITY=100
EOF
    cat<<EOF >/lib/systemd/system/zramswap.service
[Unit]
Description=Linux zramswap setup
[Service]
EnvironmentFile=-/etc/default/zramswap
ExecStart=/usr/sbin/zramswap start
ExecStop=/usr/sbin/zramswap stop
ExecReload=/usr/sbin/zramswap restart
Type=oneshot
RemainAfterExit=true
[Install]
WantedBy=multi-user.target
EOF
    cat<<'EOSH' >/usr/sbin/zramswap
#!/bin/bash
readonly CONFIG="/etc/default/zramswap"
readonly SWAP_DEV="/dev/zram0"

if command -v logger >/dev/null; then
    function elog {
        logger -s "Error: $*"
        exit 1
    }
    function wlog {
        logger -s "$*"
    }
else
    function elog {
        echo "Error: $*"
        exit 1
    }
    function wlog {
        echo "$*"
    }
fi

function start {
    wlog "Starting Zram"

    # Load config
    test -r "${CONFIG}" || wlog "Cannot read config from ${CONFIG} continuing with defaults."
    source "${CONFIG}" 2>/dev/null

    # Set defaults if not specified
    : "${ALGO:=lz4}" "${SIZE:=256}" "${PRIORITY:=100}"

    SIZE=$((SIZE * 1024 * 1024)) # convert amount from MiB to bytes

    # Prefer percent if it is set
    if [ -n "${PERCENT}" ]; then
        readonly TOTAL_MEMORY=$(awk '/MemTotal/{print $2}' /proc/meminfo) # in KiB
        readonly SIZE="$((TOTAL_MEMORY * 1024 * PERCENT / 100))"
    fi

    modprobe zram || elog "inserting the zram kernel module"
    echo -n "${ALGO}" > /sys/block/zram0/comp_algorithm || elog "setting compression algo to ${ALGO}"
    echo -n "${SIZE}" > /sys/block/zram0/disksize || elog "setting zram device size to ${SIZE}"
    mkswap "${SWAP_DEV}" || elog "initialising swap device"
    swapon -p "${PRIORITY}" "${SWAP_DEV}" || elog "enabling swap device"
}

function status {
    test -x "$(which zramctl)" || elog "install zramctl for this feature"
    test -b "${SWAP_DEV}" || elog "${SWAP_DEV} doesn't exist"
    # old zramctl doesn't have --output-all
    #zramctl --output-all
    zramctl "${SWAP_DEV}"
}

function stop {
    wlog "Stopping Zram"
    test -b "${SWAP_DEV}" || wlog "${SWAP_DEV} doesn't exist"
    swapoff "${SWAP_DEV}" 2>/dev/null || wlog "disabling swap device: ${SWAP_DEV}"
    modprobe -r zram || elog "removing zram module from kernel"
}

function usage {
    cat << EOF
Usage:
    zramswap (start|stop|restart|status)
EOF
}

case "$1" in
    start)      start;;
    stop)       stop;;
    restart)    stop && start;;
    status)     status;;
    "")         usage;;
    *)          elog "Unknown option $1";;
esac
EOSH
    chmod 755 /usr/sbin/zramswap
    systemctl enable zramswap.service
}

debian_zswap_init2() {
    local size_mb=$(($1*1024*1024))
    ( grep -v -E "^/dev/zram0" /etc/fstab ; echo "/dev/zram0   none swap sw,pri=32767 0 0"; ) | tee /etc/fstab.bak
    mv /etc/fstab.bak /etc/fstab
    cat <<EOF > /etc/udev/rules.d/99-zswap.rules
KERNEL=="zram0", ACTION=="add", ATTR{disksize}="${size_mb}", RUN="/sbin/mkswap /\$root/\$name"
EOF
    #echo "zram" > /etc/modules-load.d/zram.conf
    #fix no swap after update-initramfs -c -k $(uname -r)
    echo "zram" >> /etc/initramfs-tools/modules
    update-initramfs -c -k $(uname -r)
}
export -f debian_zswap_init2

debian_zswap_init3() {
    local zram_size=$1
    local cfg=
    # "Enable udisk2 ${zram_size}M zram swap"
    cat <<EOF >/etc/modules
$( grep -v -E 'zram' /etc/modules; echo 'zram';)
EOF
    eval $(grep -E "^VERSION_CODENAME=" /etc/os-release)
    case "$VERSION_CODENAME" in
        buster)
            DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends update && DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install udisks2
            mkdir -p /usr/local/lib/zram.conf.d/
            cfg=/usr/local/lib/zram.conf.d/zram0-env
            ;;
        bullseye)
            DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends update && DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install udisks2-zram
            mkdir -p /usr/lib/zram.conf.d/
            cfg=/usr/lib/zram.conf.d/zram0
            ;;
    esac
 
    cat << EOF > ${cfg}
ZRAM_NUM_STR=lzo
ZRAM_DEV_SIZE=$((${zram_size}*1024*1024))
SWAP=y
EOF
}
export -f debian_zswap_init3

debian_vim_init() {
    DEBIAN_FRONTEND=noninteractive apt ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }update || true
    DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install vim
    echo "mkdir -p ~/.vim/pack/plugins/start && cd ~/.vim/pack/plugins/start && git clone --depth 1 https://github.com/dhruvasagar/vim-table-mode.git"
    echo "vim -> :TableModeEnable, insert | table | val |....."
    cat <<'EOF' > /etc/vim/vimrc.local
syntax on
" color evening
set number
set nowrap
set fileencodings=utf-8,gb2312,gbk,gb18030
" set termencoding=utf-8
let &termencoding=&encoding
set fileformats=unix
set hlsearch                 " highlight the last used search pattern
set noswapfile
set tabstop=4                " 设置tab键的宽度
set shiftwidth=4             " 换行时行间交错使用4个空格
set expandtab                " 用space替代tab的输入
set autoindent               " 自动对齐
set backspace=2              " 设置退格键可用
set cindent shiftwidth=4     " 自动缩进4空格
set smartindent              " 智能自动缩进
"Paste toggle - when pasting something in, don't indent.
set pastetoggle=<F7>
set mouse=r
"disable .viminfo file
set viminfo=
let g:is_bash=1
packloadall

"新建.py,.sh文件，自动插入文件头"
autocmd BufNewFile *.py,*.c,*.sh,*.h exec ":call SetTitle()"
"定义函数SetTitle，自动插入文件头"
func SetTitle()
    if expand ("%:e") == 'sh'
        call setline(1, "#!/usr/bin/env bash")
        call setline(2, "readonly DIRNAME=\"$(readlink -f \"$(dirname \"$0\")\")\"")
        call setline(3, "readonly SCRIPTNAME=${0##*/}")
        call setline(4, "if [[ ${DEBUG-} =~ ^1|yes|true$ ]]; then")
        call setline(5, "    exec 5> \"${DIRNAME}/$(date '+%Y%m%d%H%M%S').${SCRIPTNAME}.debug.log\"")
        call setline(6, "    BASH_XTRACEFD=\"5\"")
        call setline(7, "    export PS4='[\\D{%FT%TZ}] ${BASH_SOURCE}:${LINENO}: ${FUNCNAME[0]:+${FUNCNAME[0]}(): }'")
        call setline(8, "    set -o xtrace")
        call setline(9, "fi")
        call setline(10, "VERSION+=()")
        call setline(11, "[ -e ${DIRNAME}/functions.sh ] && . ${DIRNAME}/functions.sh || { echo '**ERROR: functions.sh nofound!'; exit 1; }")
        call setline(12, "################################################################################")
        call setline(13, "usage() {")
        call setline(14, "    R='\\e[1;31m' G='\\e[1;32m' Y='\\e[33;1m' W='\\e[0;97m' N='\\e[m' usage_doc=\"$(cat <<EOF")
        call setline(15, "${*:+${Y}$*${N}\\n}${R}${SCRIPTNAME}${N}")
        call setline(16, "        -q|--quiet")
        call setline(17, "        -l|--log ${G}<int>${N} log level")
        call setline(18, "        -V|--version")
        call setline(19, "        -d|--dryrun dryrun")
        call setline(20, "        -h|--help help")
        call setline(21, "EOF")
        call setline(22, ")\"; echo -e \"${usage_doc}\"")
        call setline(23, "    exit 1")
        call setline(24, "}")
        call setline(25, "main() {")
        call setline(26, "    local opt_short=\"\"")
        call setline(27, "    local opt_long=\"\"")
        call setline(28, "    opt_short+=\"ql:dVh\"")
        call setline(29, "    opt_long+=\"quiet,log:,dryrun,version,help\"")
        call setline(30, "    __ARGS=$(getopt -n \"${SCRIPTNAME}\" -o ${opt_short} -l ${opt_long} -- \"$@\") || usage")
        call setline(31, "    eval set -- \"${__ARGS}\"")
        call setline(32, "    while true; do")
        call setline(33, "        case \"$1\" in")
        call setline(34, "            ########################################")
        call setline(35, "            -q | --quiet)   shift; QUIET=1;;")
        call setline(36, "            -l | --log)     shift; set_loglevel ${1}; shift;;")
        call setline(37, "            -d | --dryrun)  shift; DRYRUN=1;;")
        call setline(38, "            -V | --version) shift; for _v in \"${VERSION[@]}\"; do echo \"$_v\"; done; exit 0;;")
        call setline(39, "            -h | --help)    shift; usage;;")
        call setline(40, "            --)             shift; break;;")
        call setline(41, "            *)              usage \"Unexpected option: $1\";;")
        call setline(42, "        esac")
        call setline(43, "    done")
        call setline(44, "    return 0")
        call setline(45, "}")
        call setline(46, "main \"$@\"")
    endif
    if expand ("%:e") == 'py'
        call setline(1, "#!/usr/bin/env -S python3 -B")
        call setline(2, "# -*- coding: utf-8 -*-")
        call setline(3, "")
        call setline(4, "import logging, os")
        call setline(5, "from typing import Iterable, Optional, Set, Tuple, Union, Dict")
        call setline(6, "logging.basicConfig(encoding='utf-8', format='[%(funcName)s@%(filename)s(%(lineno)d)]%(name)s %(levelname)s: %(message)s', level=os.getenv('LOG', 'WARN').upper())")
        call setline(7, "logger = logging.getLogger(__name__)")
        call setline(8, "# logger.setLevel('INFO')")
        call setline(9, "")
        call setline(10, "class MyClass(object):")
        call setline(11, "    def __init__(self):")
        call setline(12, "        logger.debug('DEMO')")
        call setline(13, "")
        call setline(14, "    def create(self, text:str, val:int=10) -> Optional[Dict]:")
        call setline(15, "        return None")
        call setline(16, "")
        call setline(17, "def main():")
        call setline(18, "    return 0")
        call setline(19, "")
        call setline(20, "if __name__ == '__main__':")
        call setline(21, "    exit(main())")
    endif
    if expand ("%:e") == 'h'
        let fn = toupper(substitute(expand("%"), '[.-/]', '_', 'g'))
        let tm = strftime("%H%M%S")
        let rnd = rand()
        call setline(1, printf("#ifndef __%s_%s_%d__INC__", fn, tm, rnd))
        call setline(2, printf("#define __%s_%s_%d__INC__", fn, tm, rnd))
        call setline(3, "#ifdef __cplusplus")
        call setline(4, "extern \"C\" {")
        call setline(5, "#endif")
        call setline(6, "")
        call setline(7, "#ifdef HAVE_CONFIG_H")
        call setline(8, "#  include \"config.h\"")
        call setline(9, "#endif")
        call setline(10, "")
        call setline(11, "#ifdef __cplusplus")
        call setline(12, "}")
        call setline(13, "#endif")
        call setline(14, "#endif")
    endif
    if expand('%:t') ==# 'main.c'
        call setline(1, "#define G_ENV_DEF")
        call setline(2, "#include \"global.h\"")
        call setline(3, "int main(int argc, char *argv[]) {")
        call setline(4, "    const char* e_val = getenv(\"TRACE\");")
        call setline(5, "    if (e_val) g_env.trace_level = atoi(e_val);")
        call setline(6, "    for(int i=0;i<parse_command_line(argc, argv);i++) {")
        call setline(7, "        fprintf(stderr, \"argument %d [%s]\", i, argv[optind+i]);")
        call setline(8, "    }")
        call setline(9, "    log_info(\"Exit\");")
        call setline(10,"    return 0;")
        call setline(11,"}")
        call setline(12, "")
        call setline(13, "/* ====== uitls.h ======")
        call setline(14, "#include <stdbool.h>")
        call setline(15, "#include <stdint.h>")
        call setline(16, "#include <stddef.h>")
        call setline(17, "#include <stdio.h>")
        call setline(18, "extern const int *trace_level;")
        call setline(19, "#if defined(__WIN32__)")
        call setline(20, "    #define RED")
        call setline(21, "    #define GREEN")
        call setline(22, "    #define RESET")
        call setline(23, "#else")
        call setline(24, "    #define RED   \"\\033[0;31m\"")
        call setline(25, "    #define GREEN \"\\033[0;32m\"")
        call setline(26, "    #define RESET \"\\033[0m\"")
        call setline(27, "#endif")
        call setline(28, "#ifndef UNUSED")
        call setline(29, "#define UNUSED(x)     ((void)(x))")
        call setline(30, "#endif")
        call setline(31, "#ifndef ARRAY_LEN")
        call setline(32, "#define ARRAY_LEN(a)  (sizeof(a)/sizeof((a)[0]))")
        call setline(33, "#endif")
        call setline(34, "#ifdef DEBUG")
        call setline(35, "#include <time.h>")
        call setline(36, "#ifdef __cplusplus")
        call setline(37, "#define _AUTO_TYPE auto")
        call setline(38, "#else")
        call setline(39, "#define _AUTO_TYPE __auto_type")
        call setline(40, "#endif")
        call setline(41, "#define SHOW_EXECUTION_TIME(func_call) ({ \\")
        call setline(42, "    clock_t start = clock(); \\")
        call setline(43, "    _AUTO_TYPE _result = (func_call); \\")
        call setline(44, "    clock_t end = clock(); \\")
        call setline(45, "    double elapsed = (double)(end - start) / CLOCKS_PER_SEC; \\")
        call setline(46, "    log_debug(\"[%s] Duration: %.9f seconds\", #func_call, elapsed); \\")
        call setline(47, "    _result; \\")
        call setline(48, "})")
        call setline(49, "#else")
        call setline(50, "#define SHOW_EXECUTION_TIME(func_call) (func_call)")
        call setline(51, "#endif")
        call setline(52, "")
        call setline(53, "#ifdef CONFIG_SYSLOG")
        call setline(54, "#include <syslog.h>")
        call setline(55, "#define log_debug(fmt,args...)  { if(trace_level && *trace_level>=LOG_DEBUG) syslog(LOG_DEBUG, fmt \"\\n\", ##args); }")
        call setline(56, "#define log_info(fmt,args...)   { if(trace_level && *trace_level>=LOG_INFO)  syslog(LOG_INFO, fmt \"\\n\", ##args); }")
        call setline(57, "#define log_error(fmt,args...)  { if(trace_level && *trace_level>=LOG_ERR)   syslog(LOG_ERR, fmt \"\\n\", ##args); }")
        call setline(58, "#else")
        call setline(59, "enum { LOG_EMERG=0, LOG_ALERT=1, LOG_CRIT=2, LOG_ERR=3, LOG_WARNING=4, LOG_NOTICE=5, LOG_INFO=6, LOG_DEBUG=7 };")
        call setline(60, "#define log_debug(fmt,args...)  { if(trace_level && *trace_level>=LOG_DEBUG) fprintf(stderr, GREEN \"DEBUG\" RESET \" %s:%d \" fmt \"\\n\", __FILE__, __LINE__, ##args); }")
        call setline(61, "#define log_info(fmt,args...)   { if(trace_level && *trace_level>=LOG_INFO)  fprintf(stderr, GREEN \"INFO \" RESET \" %s:%d \" fmt \"\\n\", __FILE__, __LINE__, ##args); }")
        call setline(62, "#define log_error(fmt,args...)  { if(trace_level && *trace_level>=LOG_ERR)   fprintf(stderr, RED   \"ERROR\" RESET \" %s:%d \" fmt \"\\n\", __FILE__, __LINE__, ##args); }")
        call setline(63, "#endif")
        call setline(64, "#define CPY_MEM_STR(dst, dst_size, src, src_size) ({ int __w = snprintf(dst, dst_size, \"%.*s\", (int)src_size, src); if (__w <= 0 || (size_t)__w >= dst_size) { log_error(\"CPY_MEM_STR dst_size(%zu) != %zu\", (size_t)dst_size, (size_t)src_size); } __w; })")
        call setline(65, "#define STR_CPY(dst, dst_size, src) ({ int __w = snprintf(dst, dst_size, \"%s\", src); if (__w <= 0 || (size_t)__w >= dst_size) { log_error(\"STR_CPY dst_size(%zu) too short\", (size_t)dst_size); } __w; }) //replace strncpy")
        call setline(66, "*/")
        call setline(67, "")
        call setline(68, "/* ====== global.h ======")
        call setline(69, "typedef struct {")
        call setline(70, "    int trace_level;")
        call setline(71, "} g_env_t;")
        call setline(72, "")
        call setline(73, "#ifndef G_ENV_DEF")
        call setline(74, "    extern g_env_t g_env;")
        call setline(75, "#else")
        call setline(76, "#include \"utils.h\"")
        call setline(77, "#include <stdio.h>")
        call setline(78, "#include <stdlib.h>")
        call setline(79, "#include <getopt.h>")
        call setline(80, "g_env_t g_env = {")
        call setline(81, "    .trace_level = LOG_ERR,")
        call setline(82, "};")
        call setline(83, "const int *trace_level = &g_env.trace_level;")
        call setline(84, "const char *opt_short=\"h\";")
        call setline(85, "struct option opt_long[] = {")
        call setline(86, "    { \"help\",    no_argument, NULL, 'h' },")
        call setline(87, "    { \"version\", no_argument, NULL, 256 }, // values > 255")
        call setline(88, "    { 0, 0, 0, 0 }")
        call setline(89, "};")
        call setline(90, "")
        call setline(91, "// { \"demo\",    required_argument, NULL, 'd' }, //opt_short=\"d:\"")
        call setline(92, "// CPY_MEM_STR(g_env.demo, ARRAY_LEN(g_env.demo), optarg);")
        call setline(93, "// g_env.demo = strtol(optarg, NULL, 10); break;")
        call setline(94, "static inline void usage(const char *prog) {")
        call setline(95, "    fprintf(stderr,")
        call setline(96, "        \"Usage: %s\\n\"")
        call setline(97, "        \"    -h|--help help\\n\"")
        call setline(98, "        \"    --version\\n\"")
        call setline(99, "        , prog);")
        call setline(100, "}")
        call setline(101, "static inline int parse_command_line(int argc, char **argv) {")
        call setline(102, "    int opt, option_index;")
        call setline(103, "    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {")
        call setline(104, "        switch (opt) {")
        call setline(105, "            case 'h': usage(argv[0]); exit(0);")
        call setline(106, "            case 256:")
        call setline(107, "                fprintf(stdout, \"version\\n\");")
        call setline(108, "                exit(0);")
        call setline(109, "            default: usage(argv[0]); exit(1);")
        call setline(110, "        }")
        call setline(111, "    }")
        call setline(112, "    return (argc - optind);")
        call setline(113, "}")
        call setline(114, "#endif")
        call setline(115, "*/")
    endif
endfunc
EOF
    sed -i "s/mouse=a/mouse=/g" /usr/share/vim/vim*/defaults.vim || true
}
export -f debian_vim_init

debian_locale_init() {
    #dpkg-reconfigure locales
    command -v "locale-gen" &> /dev/null || {
        DEBIAN_FRONTEND=noninteractive apt ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }update || true
        DEBIAN_FRONTEND=noninteractive apt -y ${PROXY:+--option Acquire::http::Proxy="${PROXY}" }-oAcquire::http::User-Agent=dler --no-install-recommends install locales
    }
    sed -i "s/^# *zh_CN.UTF-8/zh_CN.UTF-8/g" /etc/locale.gen
    locale-gen
    echo -e 'LANG="zh_CN.UTF-8"\nLANGUAGE="zh_CN:zh"\nLC_ALL="zh_CN.UTF-8"\n' > /etc/default/locale
    #echo "Asia/Shanghai" > /etc/timezone
    rm -f /etc/localtime && ln -fs /usr/share/zoneinfo/Asia/Shanghai /etc/localtime
    dpkg-reconfigure -f noninteractive tzdata
    echo 'timedatectl timesync-status'
}
export -f debian_locale_init

debian_chpasswd() {
    local user=$1
    local password=$2
    # usermod -p "$(echo ${password} | openssl passwd -1 -stdin)" ${user}
    echo "${user}:${password}" |chpasswd
    # Force Users To Change Their Passwords Upon First Login
    # chage -d 0 ${user}
}
export -f debian_chpasswd

debian_autologin_root() {
    # auto login as root
    sed -i "s|#NAutoVTs=6|NAutoVTs=1|" /etc/systemd/logind.conf
    mkdir -p /etc/systemd/system/getty@tty1.service.d
    cat <<EOF | tee /etc/systemd/system/getty@tty1.service.d/override.conf
[Service]
ExecStart=
ExecStart=-/sbin/agetty --autologin root --noclear %I 38400 linux
EOF
    systemctl enable getty@tty1.service
}
export -f debian_autologin_root

debain_overlay_init() {
    cat > /etc/overlayroot.conf <<'EOF'
OVERLAY=OVERLAYFS
SKIP_OVERLAY=1
# MNT_OPTS=metacopy=on
EOF

(grep -v -E "^overlay" /etc/initramfs-tools/modules; echo "overlay"; ) | tee /etc/initramfs-tools/modules

    cat > /usr/share/initramfs-tools/hooks/overlay <<'EOF'
#!/bin/sh

. /usr/share/initramfs-tools/scripts/functions
. /usr/share/initramfs-tools/hook-functions

copy_exec /sbin/blkid
copy_exec /sbin/fsck
copy_exec /sbin/mke2fs
copy_exec /sbin/fsck.ext2
copy_exec /sbin/fsck.ext3
copy_exec /sbin/fsck.ext4
copy_exec /sbin/logsave
manual_add_modules overlay
EOF

    cat > /etc/initramfs-tools/scripts/init-bottom/init-bottom-overlay <<'EOF'
#!/bin/sh

PREREQ=""
prereqs()
{
   echo "$PREREQ"
}

case $1 in
prereqs)
   prereqs
   exit 0
   ;;
esac

. /scripts/functions

[ -f ${rootmnt}/etc/overlayroot.conf ] && . ${rootmnt}/etc/overlayroot.conf
OVERLAY_LABEL=${OVERLAY:-OVERLAY}
SKIP_OVERLAY=${SKIP_OVERLAY:-0}
grep -q -E '(^|\s)skipoverlay(\s|$)' /proc/cmdline && SKIP_OVERLAY=1

if [ "${SKIP_OVERLAY-}" = 1 ]; then
    log_begin_msg "Skipping overlay, found 'skipoverlay' in cmdline"
    log_end_msg
    exit 0
fi

log_begin_msg "Starting overlay"
log_end_msg

mkdir -p /overlay

# if we have a filesystem label of ${OVERLAY_LABEL}
# use that as the overlay, otherwise use tmpfs.
OLDEV=$(blkid -L ${OVERLAY_LABEL})
if [ -z "${OLDEV}" ]; then
    mount -t tmpfs tmpfs /overlay
else
    _checkfs_once ${OLDEV} /overlay ext4 || \
    mke2fs -FL ${OVERLAY_LABEL} -t ext4 -E lazy_itable_init,lazy_journal_init ${OLDEV}
    if ! mount -t ext4 ${OLDEV} /overlay; then
        mount -t tmpfs tmpfs /overlay
    fi
fi

# if you sudo touch /overlay/reformatoverlay
# next reboot will give you a fresh /overlay
if [ -f /overlay/reformatoverlay ]; then
    umount /overlay
    mke2fs -FL ${OVERLAY_LABEL} -t ext4 -E lazy_itable_init,lazy_journal_init ${OLDEV}
    if ! mount -t ext4 ${OLDEV} /overlay; then
        mount -t tmpfs tmpfs /overlay
    fi
fi

mkdir -p /overlay/upper
mkdir -p /overlay/work
mkdir -p /overlay/lower

log_begin_msg "mount overlay: ${MNT_OPTS:+,${MNT_OPTS}}"
log_success_msg "mount -t overlay overlay -olowerdir=/overlay/lower,upperdir=/overlay/upper,workdir=/overlay/work${MNT_OPTS:+,${MNT_OPTS}} ${rootmnt}"
log_end_msg

# make the readonly root available
mount -n -o move ${rootmnt} /overlay/lower
mount -t overlay overlay -olowerdir=/overlay/lower,upperdir=/overlay/upper,workdir=/overlay/work${MNT_OPTS:+,${MNT_OPTS}} ${rootmnt}

mkdir -p ${rootmnt}/overlay
mount -n -o rbind /overlay ${rootmnt}/overlay

# fix up fstab
# cp ${rootmnt}/etc/fstab ${rootmnt}/etc/fstab.orig
# awk '$2 != "/" {print $0}' ${rootmnt}/etc/fstab.orig > ${rootmnt}/etc/fstab
# awk '$2 == "'${rootmnt}'" { $2 = "/" ; print $0}' /etc/mtab >> ${rootmnt}/etc/fstab
# Already there?
if [ -e ${rootmnt}/etc/fstab ] && grep -qE ''^overlay[[:space:]]+/[[:space:]]+overlay'' ${rootmnt}/etc/fstab; then
    exit 0 # Do nothing
fi

FSTAB=$(awk '$2 != "/" {print $0}' ${rootmnt}/etc/fstab && awk '$2 == "'${rootmnt}'" { $2 = "/" ; print $0}' /etc/mtab)
cat>${rootmnt}/etc/fstab<<EO_FSTAB
$FSTAB
EO_FSTAB

exit 0
EOF
    chmod 755 /usr/share/initramfs-tools/hooks/overlay
    chmod 755 /etc/initramfs-tools/scripts/init-bottom/init-bottom-overlay
}
export -f debain_overlay_init

debian_minimum_init() {
    rm -rf /var/cache/apt/* \
           /var/lib/apt/lists/* \
           /var/cache/debconf/*-old \
           /var/lib/dpkg/*-old \
           /root/.bash_history \
           /root/.lesshst \
           /root/.viminfo \
           /root/.vim/ || true
    find /var/log/ -type f | xargs truncate -s0
    find /usr/share/doc -depth -type f ! -name copyright -print0 | xargs -0 rm || true
    find /usr/share/doc -empty -print0 | xargs -0 rm -rf || true
    # remove on used locale
    find /usr/share/locale -maxdepth 1 -mindepth 1 -type d ! -iname 'zh_CN*' ! -iname 'en*' | xargs -I@ rm -rf @ || true
    rm -rf /usr/share/info \
           /usr/share/lintian \
           /usr/share/linda || true
    # for file in $(find /var/lib/dpkg/info -name '*.md5sums' -o -name '*.postrm' \
    #     -o -name '*.prerm' -o -name '*.preinst' | sort); do
    #     rm $file || true
    # done
    # rm -rf /var/lib/dpkg/triggers || true
} >/dev/null 2>&1
export -f debian_minimum_init

# root user save as .bashrc
# other save as .bash_aliases
# see: /etc/skel/.bashrc
debian_bash_init() {
    local user=$1
    local busybox=${2:-}
    local home=$(getent passwd ${user} | cut -d: -f6)
    [ -z ${home} ] && return 1
    [ ${user} = "root" ] && home+=/.bashrc || home+=/.bash_aliases
    {
        [ ${user} = "root" ] && {
            cat << "EOF"
if [ -x /usr/bin/dircolors ]; then
    test -r ~/.dircolors && eval "$(dircolors -b ~/.dircolors)" || eval "$(dircolors -b)"
fi
EOF
        }
        cat <<"EOF"
umask 022

alias cal='ncal -b'
alias ls='ls --color=auto --group-directories-first'
alias ll='ls -lh'
alias rm='rm -i'
alias cp='cp -i'
alias mv='mv -i'
alias df='df -T -h --exclude-type=overlay'
alias grep='grep --color=auto'
export PS1="\[\033[1;31m\]\u\[\033[m\]@\[\033[1;32m\]\h:\[\033[33;1m\]\w\[\033[m\]$"
[ -e /usr/lib/git-core/git-sh-prompt ] && {
    source /usr/lib/git-core/git-sh-prompt
    export GIT_PS1_SHOWDIRTYSTATE=1
    export readonly PROMPT_COMMAND='__git_ps1 "\\[\\033[1;31m\\]\\u\\[\\033[m\\]@\\[\\033[1;32m\\]\\h:\\[\\033[33;1m\\]\\w\\[\\033[m\\]"  "\\\\\$ "'
}

set -o vi
export EDITOR=vi
EOF
     [[ ${busybox} =~ ^1|yes|true$ ]] && cat <<'EOF'
bb_cmd() {
    for i in $*; do
        alias $i="$(busybox which $i || echo busybox $i)"
    done
}
for c in $(busybox --list)
do
    command -v "${c}" &> /dev/null || bb_cmd $c
done
EOF
    } > ${home}
    chown ${user}:${user} ${home}
}
export -f debian_bash_init

debian_service_init() {
    systemctl set-default multi-user.target
    local netsvc=networking.service
    {
        systemctl list-unit-files -t service | egrep -v "getty|console-setup.service|keyboard-setup.service|ssh.service|rsyslog.service|cron.service|sysstat.service|systemd-timesyncd.service|${netsvc}" | awk '$2 == "enabled" {printf "systemctl disable %s\n", $1}'
        echo "systemctl enable ${netsvc}"
        systemctl list-unit-files -t timer  | grep enabled | egrep -v "logrotate.timer|sysstat-collect.timer|sysstat-summary.timer" | awk '{print "systemctl disable", $1}'
    } | bash -x || true
}
export -f debian_service_init

# # /etc/sudoers.d/testuser
# Cmnd_Alias SHUTDOWN = /usr/sbin/halt, /usr/sbin/shutdown, \
# /usr/sbin/poweroff, /usr/sbin/reboot, /usr/sbin/init, /usr/bin/systemctl, \
# /usr/bin/ls
# #test  ALL=(ALL)       ALL, !SHUTDOWN
# testuser  ALL=(ALL)       !ALL, SHUTDOWN

