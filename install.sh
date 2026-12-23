#!/usr/bin/env bash
# install.sh — Install Linux 6.18 and Debian on the LLM630 Compute Kit over USB, with adb.
#
# Usage: ./install.sh check          # what is on the board; changes nothing
#        ./install.sh backup         # copy all boot partitions to backups/<date>
#        ./install.sh install        # back up, install, restart; asks before it writes
#        ./install.sh kernel VERSION # give the installed Debian another kernel, 6.18 or 7.3; asks, too
#        ./install.sh restore DIR    # write kernel and dtb of a backup to slot A; asks, too
#   Needs the results of kernel/6.18/build.sh and rootfs/build.sh; "kernel" those of
#   kernel/VERSION/build.sh.
#
# Slot A gets the 6.18 kernel, slot B keeps the stock one, or gets a copy of it when the board
# still runs it from A. The stock root file system stays; Debian goes to its directory
# /debian13. An installed Debian becomes /debian13.old; its /home, Wi-Fi networks and SSH host
# keys are taken over. The /home on the microSD card is not touched.
#
# "kernel" saves dtb and kernel of slot A in backups/, writes those of build/kernel-VERSION
# there, adds their modules to /lib/modules and restarts. Debian and slot B stay as they are.
set -euo pipefail

TOP="$(cd "$(dirname "$0")" && pwd)"
KERNEL="$TOP/build/kernel-6.18/kernel_signed.img"
DTB="$TOP/build/kernel-6.18/dtb_signed.img"
ROOTFS="$TOP/build/rootfs/rootfs.tar"
DISK=/dev/mmcblk0
MNT=/run/llm630-install
STAGING=$MNT/llm630-install
WRITTEN=/run/llm630-written   # on the board until it restarts: slot A was changed
# Name and size in KiB of the partitions; number 16 is the root file system.
PARTITIONS=(spl:768 ddrinit:512 atf:256 atf_b:256 uboot:1536 uboot_b:1536 env:1024 logo:6144
    logo_b:6144 optee:1024 optee_b:1024 dtb:1024 dtb_b:1024 kernel:262144 kernel_b:262144)

say() { echo "== $*"; }
fail() { echo "install.sh: $*" >&2; exit 1; }
confirm() {
    local answer
    read -r -p "$1 Type yes: " answer
    [ "$answer" = yes ] || fail "stopped; nothing was written"
}

# The old adbd of the stock system has only a terminal: it changes line ends, returns no exit
# status and passes no standard input on. Files go by "adb push" and "adb pull".
text() { adb shell "$1" < /dev/null 2> /dev/null | tr -d '\r'; }

# Runs a shell script as root on the board. Its status comes as the last line.
board() {
    local script="set -e; $1" out
    out="$(text "${SUDO}sh -c '${script//\'/\'\\\'\'}' 2>&1; echo \"@\$?\"")" || return 1
    if [ "${out##*@}" != 0 ]; then
        echo "${out%@*}" >&2
        return 1
    fi
    out="${out%@0}"
    printf '%s' "$out"
}

hash_of() { sha256sum "$1" | cut -d' ' -f1; }
board_hash() {  # partition number, bytes
    board "head -c $2 ${DISK}p$1 | sha256sum" | cut -d' ' -f1
}
need_image() {  # files
    local f
    for f in "$@"; do
        [ "$(od -An -tx4 -j4 -N4 "$f" | tr -d ' ')" = 55543322 ] || fail "not a signed image: $f"
    done
}

# Finds the board and sets SUDO, SYSTEM (stock or debian) and SLOT (A or B).
find_board() {
    local i name size got
    command -v adb > /dev/null || fail "adb is not installed"
    [ "$(adb devices | grep -cw device)" = 1 ] || fail "connect one board with adb; see: adb devices"
    SUDO=
    [ "$(text 'id -u')" = 0 ] || SUDO='sudo -n '
    i=0
    for p in "${PARTITIONS[@]}"; do
        i=$((i + 1)) name="${p%:*}" size="${p#*:}"
        want+="$i $name $((size * 2))"$'\n'
    done
    got="$(board "i=1; while [ \$i -le 15 ]; do d=/sys/class/block/mmcblk0p\$i
        echo \$i \$(sed -n s/^PARTNAME=//p \$d/uevent) \$(cat \$d/size); i=\$((i + 1)); done")"
    [ "$got" = "${want%$'\n'}" ] || fail "this board has other partitions than the LLM630 Compute Kit"
    case "$(board 'uname -r')" in
        4.19.*) SYSTEM=stock ;;
        6.18.* | 7.3.*) SYSTEM=debian ;;
        *) fail "unknown system on the board" ;;
    esac
    if [ "$SYSTEM" = debian ]; then
        got="$(board 'boot-slot')"
        case "$got" in *"from A"*) SLOT=A ;; *"from B"*) SLOT=B ;; *) fail "unknown boot slot" ;; esac
        [ "$(board 'findmnt -no FSROOT /')" = /debian13 ] ||
            fail "Debian does not run from /debian13"
    else
        # Not the register: the stock system already chooses A for the next start there.
        got="$(board 'fw_printenv -n bootsystem')"
        case "$got" in A | B) SLOT="$got" ;; *) fail "unknown boot slot" ;; esac
    fi
    say "$SYSTEM system, running from slot $SLOT"
}

# A directory for files on their way, on the eMMC because some are large
open_staging() {
    board "mkdir -p $MNT; mountpoint -q $MNT || mount ${DISK}p16 $MNT
        rm -rf $STAGING; mkdir $STAGING; chown $(text 'id -u') $STAGING
        [ \$(df --output=avail -m $MNT | tail -n 1) -ge 4000 ] || { echo 'less than 4 GB free'; exit 1; }"
}
close_staging() { board "rm -r $STAGING; umount $MNT; rmdir $MNT"; }

backup() {  # [partition numbers; all without]
    local dir i=0 file
    dir="$TOP/backups/$(date +%Y%m%d-%H%M%S)"
    mkdir -p "$dir"
    say "backing up to $dir"
    open_staging
    for p in "${PARTITIONS[@]}"; do
        i=$((i + 1)) file="$dir/$(printf %02d $i)-${p%:*}.img"
        [ $# = 0 ] || [[ " $* " = *" $i "* ]] || continue
        board "cp ${DISK}p$i $STAGING/part; chmod a+r $STAGING/part"
        adb pull "$STAGING/part" "$file" > /dev/null
        [ "$(hash_of "$file")" = "$(board_hash $i $((${p#*:} * 1024)))" ] || fail "bad copy of ${p%:*}"
    done
    close_staging
    (cd "$dir" && sha256sum ./*.img > SHA256SUMS)
    chmod a-w "$dir"/*
    BACKUP="$dir"
}

write_image() {  # file, partition number
    local size
    size="$(stat -c %s "$1")"
    say "writing $(basename "$1") to ${PARTITIONS[$2 - 1]%:*}"
    board "touch $WRITTEN"
    adb push "$1" /tmp/llm630.img > /dev/null
    board "echo '$(hash_of "$1")  /tmp/llm630.img' | sha256sum -c - > /dev/null
        dd if=/tmp/llm630.img of=${DISK}p$2 bs=1M conv=fsync 2> /dev/null
        rm /tmp/llm630.img; echo 3 > /proc/sys/vm/drop_caches"
    [ "$(board_hash "$2" "$size")" = "$(hash_of "$1")" ] ||
        fail "${PARTITIONS[$2 - 1]%:*} was not written correctly: do not switch the board off, try again"
}

# Slot B must start the stock system when the kernel in slot A does not.
check_slot_b() {
    [ "$(board_hash 15 "$(stat -c %s "$KERNEL")")" != "$(hash_of "$KERNEL")" ] ||
        fail "slot B has the kernel to write, not the stock one"
    [ "$(board "head -c 8 ${DISK}p15 | od -An -tx4" | awk '{print $2}')" = 55543322 ] ||
        fail "slot B has no kernel"
}

# The stock kernel is the only one that this board can fall back to, so be sure that A has it.
check_slot_a() {
    board "[ ! -e $WRITTEN ]" || fail "slot A was changed since the start: restart the board first"
    [ "$(board_hash 14 "$(stat -c %s "$KERNEL")")" != "$(hash_of "$KERNEL")" ] ||
        fail "slot A has the 6.18 kernel already: restart the board first"
}

copy_a_to_b() {
    [ "$SYSTEM$SLOT" = stockA ] || fail "slot A does not run the stock system"
    check_slot_a
    say "copying the stock kernel and dtb to slot B"
    board "cmp -s ${DISK}p14 ${DISK}p15 || dd if=${DISK}p14 of=${DISK}p15 bs=1M conv=fsync 2> /dev/null
        cmp -s ${DISK}p12 ${DISK}p13 || dd if=${DISK}p12 of=${DISK}p13 bs=1M conv=fsync 2> /dev/null
        echo 3 > /proc/sys/vm/drop_caches
        cmp ${DISK}p14 ${DISK}p15; cmp ${DISK}p12 ${DISK}p13"
}

# Unpacks Debian next to the installed one and exchanges them at the end.
install_rootfs() {
    local xattrs="--xattrs --xattrs-include=*"
    say "copying Debian ($(($(stat -c %s "$ROOTFS") / 1000000)) MB)"
    open_staging
    adb push "$ROOTFS" $STAGING/rootfs.tar > /dev/null
    say "unpacking"
    # The stock kernel cannot store capabilities. Only GStreamer's PTP clock has one.
    [ "$SYSTEM" = debian ] || xattrs="--xattrs --xattrs-exclude=security.*"
    board "cd $MNT
        rm -rf debian13.new
        echo '$(hash_of "$ROOTFS")  llm630-install/rootfs.tar' | sha256sum -c - > /dev/null
        mkdir debian13.new
        tar -xpf llm630-install/rootfs.tar --numeric-owner $xattrs -C debian13.new
        if [ -d debian13 ]; then
            cp -a debian13/etc/ssh/ssh_host_* debian13.new/etc/ssh/ 2> /dev/null || true
            n=etc/NetworkManager/system-connections
            cp -a debian13/\$n/. debian13.new/\$n/
            cp -a debian13/home/. debian13.new/home/   # what is there without a microSD card
            rm -rf debian13.old
            mv debian13 debian13.old
        fi
        mv debian13.new debian13
        sync"
    close_staging
}

# Puts the modules of one kernel into the Debian that runs. Those of other kernels stay.
install_modules() {  # directory with the name of the kernel's release
    local release tar=/tmp/llm630-modules.tar
    release="$(basename "$1")"
    [[ "$release" =~ ^[0-9]+\.[0-9]+\.[0-9]+[-+.0-9a-z]*$ ]] || fail "not a kernel release: $release"
    say "copying the modules of $release"
    tar -C "$(dirname "$1")" --owner=0 --group=0 --exclude="$release/build" -cf "$TOP/build/modules.tar" "$release"
    adb push "$TOP/build/modules.tar" $tar > /dev/null
    board "echo '$(hash_of "$TOP/build/modules.tar")  $tar' | sha256sum -c - > /dev/null
        cd /lib/modules
        rm -rf llm630-new llm630-old; mkdir llm630-new
        tar -xf $tar -C llm630-new; rm $tar
        [ ! -d $release ] || mv $release llm630-old
        mv llm630-new/$release $release
        rm -rf llm630-new llm630-old
        depmod $release; sync"
    rm "$TOP/build/modules.tar"
}

# Returns when the board runs a new start of the given kernel version.
restart() {
    local old id
    say "restarting"
    old="$(board 'cat /proc/sys/kernel/random/boot_id')"
    if [ "$SYSTEM" = debian ]; then
        board 'boot-slot A'
    else
        board '/soc/scripts/S99checkboot systemA > /dev/null'
    fi
    board 'sync; reboot' 2> /dev/null || true   # the connection may end before the answer
    for _ in $(seq 90); do
        sleep 2
        id="$(timeout 10 adb shell cat /proc/sys/kernel/random/boot_id 2> /dev/null < /dev/null | tr -d '\r')" || continue
        if [ -z "$id" ] || [ "$id" = "$old" ]; then continue; fi
        case "$(timeout 10 adb shell uname -r 2> /dev/null < /dev/null | tr -d '\r')" in
            "$1".*) return 0 ;;
            4.19.*) fail "the stock system started instead; its log of the other one is in /sys/fs/pstore or /var/lib/systemd/pstore" ;;
        esac
    done
    fail "the board does not answer on adb after three minutes"
}

want=
case "${1:-}" in
    check)
        find_board
        for p in 12:dtb 13:dtb_b 14:kernel 15:kernel_b; do
            echo "${p#*:}: $(board "cat ${DISK}p${p%:*} | sha256sum" | cut -c1-16)"
        done
        ;;
    backup)
        find_board
        backup
        ;;
    install)
        for f in "$KERNEL" "$DTB" "$ROOTFS"; do [ -s "$f" ] || fail "missing: $f"; done
        need_image "$KERNEL" "$DTB"
        find_board
        [ "$SYSTEM" = stock ] || [ "$SLOT" = A ] || fail "6.18 runs from slot B; only A is supported"
        if [ "$SYSTEM$SLOT" = stockA ]; then check_slot_a; else check_slot_b; fi
        echo "This works only on the M5Stack LLM630 Compute Kit. It will"
        echo "- save the boot partitions in backups/ on this computer"
        [ "$SYSTEM$SLOT" != stockA ] || echo "- copy the stock kernel from slot A to slot B"
        echo "- write the 6.18 kernel to slot A"
        echo "- put Debian into /debian13, keep an installed one as /debian13.old and delete an older .old"
        echo "- restart the board"
        confirm "Do not switch the board off until it is done. Continue?"
        backup
        install_rootfs
        [ "$SYSTEM$SLOT" != stockA ] || copy_a_to_b
        write_image "$DTB" 12
        write_image "$KERNEL" 14
        restart 6.18
        # The mark that makes the next reset start Debian again is set at the end of its start.
        timeout 120 adb shell systemctl is-system-running --wait < /dev/null > /dev/null ||
            fail "Debian started, but something failed; see: systemctl --failed"
        say "installed; the backup is in $BACKUP"
        ;;
    kernel)
        version="${2:-}"
        KERNEL="$TOP/build/kernel-$version/kernel_signed.img"
        DTB="$TOP/build/kernel-$version/dtb_signed.img"
        if [ -z "$version" ] || [ ! -s "$KERNEL" ] || [ ! -s "$DTB" ]; then
            fail "usage: ./install.sh kernel VERSION, after kernel/VERSION/build.sh"
        fi
        modules=("$TOP/build/kernel-$version/modules/lib/modules/$version".*)
        if [ ${#modules[@]} != 1 ] || [ ! -f "${modules[0]}/modules.dep" ]; then
            fail "no modules in build/kernel-$version"
        fi
        need_image "$KERNEL" "$DTB"
        find_board
        [ "$SYSTEM$SLOT" = debianA ] || fail "this needs our Debian, running from slot A; see: ./install.sh install"
        check_slot_b
        echo "This works only on the M5Stack LLM630 Compute Kit. It will"
        echo "- save dtb and kernel of slot A in backups/ on this computer"
        echo "- put the modules of $(basename "${modules[0]}") into /lib/modules"
        echo "- write the $version kernel to slot A"
        echo "- restart the board"
        confirm "Do not switch the board off until it is done. Continue?"
        backup 12 14
        install_modules "${modules[0]}"
        write_image "$DTB" 12
        write_image "$KERNEL" 14
        restart "$version"
        timeout 120 adb shell systemctl is-system-running --wait < /dev/null > /dev/null ||
            fail "Debian started, but something failed; see: systemctl --failed"
        say "runs $(text 'uname -r'); the kernel before is in $BACKUP"
        ;;
    restore)
        dir="${2:-}"
        [ -f "$dir/SHA256SUMS" ] || fail "usage: ./install.sh restore BACKUP_DIR"
        (cd "$dir" && grep -E '(12-dtb|14-kernel)\.img$' SHA256SUMS | sha256sum -c --quiet -) ||
            fail "the backup is damaged"
        need_image "$dir/12-dtb.img" "$dir/14-kernel.img"
        find_board
        confirm "Write kernel and dtb of $dir to slot A?"
        write_image "$dir/12-dtb.img" 12
        write_image "$dir/14-kernel.img" 14
        say "done; restart the board to use them"
        ;;
    *)
        sed -n '2,/^set/p' "$0" | grep '^#' | cut -c3- >&2
        exit 1
        ;;
esac
