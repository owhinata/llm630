#!/usr/bin/env bash
# install.sh — Install Linux 7.3 and Debian on the LLM630 Compute Kit over USB, with adb.
#
# Usage: ./install.sh check          # what is on the board; changes nothing
#        ./install.sh backup         # copy all boot partitions to backups/<date>
#        ./install.sh install        # back up, install, restart; asks before it writes
#        ./install.sh kernel VERSION # give the installed Debian another kernel, 6.18 or 7.3; asks, too
#        ./install.sh restore DIR    # write kernel and dtb of a backup to slot A; asks, too
#   Needs the results of kernel/7.3/build.sh and rootfs/build.sh; "kernel" those of
#   kernel/VERSION/build.sh.
#
# Slot A gets the 7.3 kernel, slot B keeps the stock one, or gets a copy of it when the board
# still runs it from A. The stock root file system stays; Debian goes to its directory
# /debian13. An installed Debian becomes /debian13.old; its /home, Wi-Fi networks and SSH host
# keys are taken over. The /home on the microSD card is not touched.
#
# "kernel" saves dtb and kernel of slot A and the modules of that kernel in backups/, writes
# dtb and kernel of build/kernel-VERSION there, adds their modules to /lib/modules and
# restarts. The rest of Debian and slot B stay as they are. "restore" writes the three back.
# tests/install_modules.sh tests the handling of the modules without a board.
set -euo pipefail

TOP="$(cd "$(dirname "$0")" && pwd)"
VERSION=7.3                   # the kernel of "install"; rootfs/build.sh puts its modules into Debian
KERNEL="$TOP/build/kernel-$VERSION/kernel_signed.img"
DTB="$TOP/build/kernel-$VERSION/dtb_signed.img"
ROOTFS="$TOP/build/rootfs/rootfs.tar"
DISK=/dev/mmcblk0
MNT=/run/llm630-install
STAGING=$MNT/llm630-install
TMP=/tmp                      # on the board, for small files on their way
MODDIR=/lib/modules           # Debian's modules; find_board knows where they are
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

# The modules that kernel/VERSION/build.sh made with its kernel: one directory, which has the
# name of the kernel's release. Sets BUILT to it.
built_modules() {  # version
    local dirs=("$TOP/build/kernel-$1/modules/lib/modules/$1".*)
    if [ ${#dirs[@]} != 1 ] || [ ! -f "${dirs[0]}/modules.dep" ]; then
        fail "no modules in build/kernel-$1"
    fi
    check_release "$(basename "${dirs[0]}")"
    BUILT="${dirs[0]}"
}

# Every module below a directory with its hash, in the order of the names.
module_hashes() {  # directory with the modules of one release
    (cd "$1" && find . -name '*.ko' -type f -exec sha256sum {} + | sort -k 2)
}

# The same for the modules of one release in the file with Debian. tar runs the command once
# for each module, with the module on standard input and its name in TAR_FILENAME. Fails when
# tar does: what it gave before an error is not the list.
rootfs_module_hashes() {  # file with Debian, release
    local list
    # shellcheck disable=SC2016  # the shell that tar starts expands it
    list="$(tar -xf "$1" --wildcards "./usr/lib/modules/$2/*.ko" \
        --to-command='echo "$(sha256sum | cut -d" " -f1)  ./${TAR_FILENAME#./usr/lib/modules/*/}"' \
        2> /dev/null)" || return
    sort -k 2 <<< "$list"
}

# Debian brings the modules of one kernel: those that rootfs/build.sh found in build/kernel-X.
# A kernel of another release would start it without Axera's drivers, and one of another build
# with drivers that were not made for it. So "install" takes a file with Debian only when it
# has the modules of the kernel to write: the same files under the name of its release, with
# a modules.dep that knows them.
check_rootfs() {  # file with Debian, version of the kernel to write
    local release built dep in_rootfs
    built_modules "$2"
    release="$(basename "$BUILT")"
    built="$(module_hashes "$BUILT")"
    [ -n "$built" ] || fail "no modules in build/kernel-$2"
    # A file that ends early can have all of this and still not unpack on the board.
    tar -tf "$1" > /dev/null 2>&1 || fail "$1 is not a complete tar file: run rootfs/build.sh"
    # Each tar has to end well: one that fails has not shown all there is.
    if ! dep="$(tar -xOf "$1" "./usr/lib/modules/$release/modules.dep" 2> /dev/null)" ||
        ! in_rootfs="$(rootfs_module_hashes "$1" "$release")" ||
        [ "$in_rootfs" != "$built" ] || ! grep -q '^updates/ax_osal\.ko:' <<< "$dep"; then
        fail "$1 does not have the modules of build/kernel-$2 ($release): run rootfs/build.sh after kernel/$2/build.sh"
    fi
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
        4.19.*) SYSTEM=stock MODDIR=/debian13/lib/modules ;;
        6.18.* | 7.3.*) SYSTEM=debian MODDIR=/lib/modules ;;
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
    backup_modules "$dir"
    close_staging
    (cd "$dir" && find . -maxdepth 1 \( -name '*.img' -o -name 'modules-*.tar' \) | sort |
        xargs sha256sum > SHA256SUMS)
    chmod a-w "$dir"/*
    BACKUP="$dir"
}

# The kernel of slot A works only with the modules of its own build, so they are saved with it.
backup_modules() {  # directory of the backup
    local release file
    [ "$SYSTEM$SLOT" = debianA ] || return 0
    release="$(board 'uname -r')"
    file="$1/modules-$release.tar"
    board "tar -C $MODDIR -cf $STAGING/modules.tar $release; chmod a+r $STAGING/modules.tar"
    adb pull "$STAGING/modules.tar" "$file" > /dev/null
    [ "$(hash_of "$file")" = "$(board "sha256sum < $STAGING/modules.tar" | cut -d' ' -f1)" ] ||
        fail "bad copy of the modules"
    board "rm $STAGING/modules.tar"
}

# Fails when the files of a backup that "restore" writes are not those that were saved. What was
# saved is what SHA256SUMS names: the two images and, in a backup that has them, the modules of
# that kernel. A file that is named there and is gone must not look like one that never was.
# Sets MODULES to the name of the file with the modules, or to nothing.
check_backup() {  # directory of the backup
    local names f files=(12-dtb.img 14-kernel.img)
    [ -f "$1/SHA256SUMS" ] || fail "usage: ./install.sh restore BACKUP_DIR"
    names="$(awk '{ sub(/^\*?(\.\/)?/, "", $2); print $2 }' "$1/SHA256SUMS")"
    MODULES="$(grep -x 'modules-[^/]*\.tar' <<< "$names" || true)"
    [ "$(grep -c . <<< "$MODULES")" -le 1 ] || fail "the backup has the modules of more than one kernel"
    [ -z "$MODULES" ] || files+=("$MODULES")
    for f in "$1"/modules-*.tar; do
        [ ! -e "$f" ] || [ "${f##*/}" = "$MODULES" ] || fail "SHA256SUMS of the backup does not name ${f##*/}"
    done
    for f in "${files[@]}"; do
        [ "$(grep -cxF "$f" <<< "$names")" = 1 ] || fail "SHA256SUMS of the backup does not name $f once"
        [ -f "$1/$f" ] || fail "the backup has lost $f"
    done
    (cd "$1" && awk -v files=" ${files[*]} " '
        { name = $2; sub(/^\*?(\.\/)?/, "", name) } index(files, " " name " ")' SHA256SUMS |
        sha256sum -c --quiet -) || fail "the backup is damaged"
    need_image "$1/12-dtb.img" "$1/14-kernel.img"
}

# An image goes to the board and is checked there; nothing is written yet.
stage_image() {  # file, partition number
    adb push "$1" "$TMP/llm630-$2.img" > /dev/null
    board "echo '$(hash_of "$1")  $TMP/llm630-$2.img' | sha256sum -c - > /dev/null"
}

flash_image() {  # file, partition number; after stage_image
    local size
    size="$(stat -c %s "$1")"
    say "writing $(basename "$1") to ${PARTITIONS[$2 - 1]%:*}"
    board "touch $WRITTEN
        echo '$(hash_of "$1")  $TMP/llm630-$2.img' | sha256sum -c - > /dev/null
        dd if=$TMP/llm630-$2.img of=${DISK}p$2 bs=1M conv=fsync 2> /dev/null
        rm $TMP/llm630-$2.img; echo 3 > /proc/sys/vm/drop_caches"
    [ "$(board_hash "$2" "$size")" = "$(hash_of "$1")" ] ||
        fail "${PARTITIONS[$2 - 1]%:*} was not written correctly: do not switch the board off, try again"
}

write_image() {  # file, partition number
    stage_image "$@"
    flash_image "$@"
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
        fail "slot A has the $VERSION kernel already: restart the board first"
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

# Puts the modules of one kernel, from a tar file on the board, into Debian. Those of other
# kernels stay. All that can fail is done next to the installed modules; these change only at
# the end, by renaming, and come back when that fails.
put_modules() {  # tar file on the board, its hash, release, "depmod" or "as-is"
    local new=.llm630-new/lib/modules
    board "cd $MODDIR
        rm -rf .llm630-new .llm630-old
        mkdir -p $new
        if ! { echo '$2  $1' | sha256sum -c - > /dev/null && tar -xf $1 -C $new &&
                { [ $4 = as-is ] || depmod -b $MODDIR/.llm630-new $3; } &&
                [ -s $new/$3/modules.dep ]; }; then
            rm -rf .llm630-new $1
            echo 'the modules of $3 are not complete; those on the board are as before'
            exit 1
        fi
        [ ! -d $3 ] || mv $3 .llm630-old
        if ! mv $new/$3 $3; then
            [ ! -d .llm630-old ] || mv .llm630-old $3
            rm -rf .llm630-new $1
            echo 'the modules of $3 could not be put in place; those on the board are as before'
            exit 1
        fi
        rm -rf .llm630-new .llm630-old $1
        sync"
}

check_release() {
    [[ "$1" =~ ^[0-9]+\.[0-9]+\.[0-9]+[-+.0-9a-z]*$ ]] || fail "not a kernel release: $1"
}

install_modules() {  # directory with the name of the kernel's release
    local release hash
    release="$(basename "$1")"
    check_release "$release"
    say "copying the modules of $release"
    tar -C "$(dirname "$1")" --owner=0 --group=0 --exclude="$release/build" -cf "$TOP/build/modules.tar" "$release"
    hash="$(hash_of "$TOP/build/modules.tar")"
    adb push "$TOP/build/modules.tar" "$TMP/llm630-modules.tar" > /dev/null
    rm "$TOP/build/modules.tar"
    put_modules "$TMP/llm630-modules.tar" "$hash" "$release" depmod
}

# The modules that a backup has for its kernel. Without a Debian on the board there is no place
# for them.
restore_modules() {  # modules-RELEASE.tar of a backup
    local release
    release="$(basename "$1" .tar)"
    release="${release#modules-}"
    check_release "$release"
    if ! board "[ -d $MODDIR ]"; then
        say "no Debian on the board: the modules of the backup are left out"
        return 0
    fi
    say "putting back the modules of $release"
    adb push "$1" "$TMP/llm630-modules.tar" > /dev/null
    put_modules "$TMP/llm630-modules.tar" "$(hash_of "$1")" "$release" as-is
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

# A test takes the functions above and stops here.
[ "${BASH_SOURCE[0]}" = "$0" ] || return 0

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
        check_rootfs "$ROOTFS" "$VERSION"
        find_board
        [ "$SYSTEM" = stock ] || [ "$SLOT" = A ] || fail "Debian runs from slot B; only A is supported"
        if [ "$SYSTEM$SLOT" = stockA ]; then check_slot_a; else check_slot_b; fi
        echo "This works only on the M5Stack LLM630 Compute Kit. It will"
        echo "- save the boot partitions in backups/ on this computer"
        [ "$SYSTEM$SLOT" != stockA ] || echo "- copy the stock kernel from slot A to slot B"
        echo "- write the $VERSION kernel to slot A"
        echo "- put Debian into /debian13, keep an installed one as /debian13.old and delete an older .old"
        echo "- restart the board"
        confirm "Do not switch the board off until it is done. Continue?"
        backup
        install_rootfs
        [ "$SYSTEM$SLOT" != stockA ] || copy_a_to_b
        write_image "$DTB" 12
        write_image "$KERNEL" 14
        restart "$VERSION"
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
        built_modules "$version"
        need_image "$KERNEL" "$DTB"
        find_board
        [ "$SYSTEM$SLOT" = debianA ] || fail "this needs our Debian, running from slot A; see: ./install.sh install"
        check_slot_b
        echo "This works only on the M5Stack LLM630 Compute Kit. It will"
        echo "- save dtb and kernel of slot A and the modules of that kernel in backups/ on this computer"
        echo "- put the modules of $(basename "$BUILT") into /lib/modules"
        echo "- write the $version kernel to slot A"
        echo "- restart the board"
        confirm "Do not switch the board off until it is done. Continue?"
        backup 12 14
        # All that comes over USB first: when that fails, the board is as it was.
        stage_image "$DTB" 12
        stage_image "$KERNEL" 14
        install_modules "$BUILT"
        flash_image "$DTB" 12
        flash_image "$KERNEL" 14
        restart "$version"
        timeout 120 adb shell systemctl is-system-running --wait < /dev/null > /dev/null ||
            fail "Debian started, but something failed; see: systemctl --failed"
        say "runs $(text 'uname -r'); the kernel before is in $BACKUP"
        ;;
    restore)
        dir="${2:-}"
        check_backup "$dir"
        find_board
        if [ -z "$MODULES" ]; then
            confirm "Write kernel and dtb of $dir to slot A?"
        else
            confirm "Write kernel and dtb of $dir to slot A, and the modules of that kernel to Debian?"
        fi
        stage_image "$dir/12-dtb.img" 12
        stage_image "$dir/14-kernel.img" 14
        [ -z "$MODULES" ] || restore_modules "$dir/$MODULES"
        flash_image "$dir/12-dtb.img" 12
        flash_image "$dir/14-kernel.img" 14
        say "done; restart the board to use them"
        ;;
    *)
        sed -n '2,/^set/p' "$0" | grep '^#' | cut -c3- >&2
        exit 1
        ;;
esac
