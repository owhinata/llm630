#!/usr/bin/env bash
# Started by build.sh in its container. Argument: owner of the result.
set -euo pipefail

mkdir /binfmt && mount -t binfmt_misc none /binfmt
# The start of an ELF file for arm64 and the bits to compare
magic='\x7fELF\x02\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\xb7\x00'
mask='\xff\xff\xff\xff\xff\xff\xff\x00\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff'
printf '%s' ":arm64:M::$magic:$mask:/usr/bin/qemu-aarch64-static:OCF" > /binfmt/register

# shellcheck disable=SC2016  # mmdebstrap sets $1 of the hooks to the new root
mmdebstrap --architectures=arm64 --variant=apt --mode=root \
    --include="$(sed 's/#.*//' /in/packages | xargs | tr ' ' ,)" \
    --customize-hook='tar-in /out/add.tar /' \
    --customize-hook='for m in "$1"/usr/lib/modules/*; do chroot "$1" depmod "${m##*/}"; done' \
    --customize-hook='chroot "$1" ldconfig' \
    --customize-hook='chroot "$1" passwd -l root' \
    --customize-hook='chroot "$1" groupadd --system axera' \
    --customize-hook='chroot "$1" useradd -m -u 1000 -s /bin/bash -G sudo,axera,adm,video,audio debian' \
    --customize-hook='rm -f "$1"/etc/ssh/ssh_host_*' \
    --customize-hook='chroot "$1" dpkg-query -W > /out/packages.txt' \
    trixie /out/rootfs.tar
chown "$1" /out/rootfs.tar /out/packages.txt
