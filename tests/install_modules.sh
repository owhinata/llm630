#!/usr/bin/env bash
# install_modules.sh — Test how install.sh handles the modules, without a board.
#
# Usage: tests/install_modules.sh
#
# The functions of install.sh run as they are. In place of the board, "adb" runs the board's
# side in a temporary directory, with a depmod that fails on request.
set -euo pipefail

INSTALL="$(cd "$(dirname "$0")/.." && pwd)/install.sh"
# shellcheck source-path=SCRIPTDIR source=../install.sh
source "$INSTALL"

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/board/tmp" "$T/board/staging" "$T/board/lib/modules" "$T/pc"
MODDIR="$T/board/lib/modules" TMP="$T/board/tmp" STAGING="$T/board/staging" TOP="$T/pc"
SUDO='' SYSTEM=debian SLOT=A
RUNNING=7.3.10+   # what the board's "uname -r" says
mkdir "$TOP/build"

cat > "$T/bin/depmod" << EOF
#!/bin/sh
# depmod -b BASE RELEASE
[ ! -e "$T/depmod-fails" ] || { echo "depmod: failed for the test" >&2; exit 1; }
[ "\$1" = -b ] && [ -d "\$2/lib/modules/\$3" ] || exit 2
echo "updates/ax_osal.ko:" > "\$2/lib/modules/\$3/modules.dep"
EOF
cat > "$T/bin/uname" << EOF
#!/bin/sh
cat "$T/uname"
EOF
chmod +x "$T/bin/depmod" "$T/bin/uname"
echo "$RUNNING" > "$T/uname"

adb() {
    case "$1" in
        shell) PATH="$T/bin:$PATH" sh -c "$2" ;;
        push)
            cp "$2" "$3"
            [ ! -e "$T/push-damages" ] || echo damaged >> "$3"
            ;;
        pull) cp "$2" "$3" ;;
    esac
}

# A kernel's modules as build.sh leaves them: build/kernel-X/modules/lib/modules/RELEASE
build_of() {  # release, text that tells this build from another
    local dir="$TOP/build/$2/lib/modules/$1"
    mkdir -p "$dir/updates"
    echo "$2" > "$dir/updates/ax_osal.ko"
    echo "$dir"
}
on_board() { cat "$MODDIR/$1/updates/ax_osal.ko" 2> /dev/null || echo none; }
state() {  # every file of the modules with its hash, every directory, and what is on its way
    (cd "$MODDIR" && find . -type f | sort | xargs sha256sum && find . -type d | sort)
    find "$TMP" -mindepth 1
}

tests=0
ok() { tests=$((tests + 1)); echo "ok $tests - $1"; }
is() {  # what it is, what it has to be, name
    [ "$1" = "$2" ] || { echo "not ok - $3: is '$1', not '$2'" >&2; exit 1; }
    ok "$3"
}
fails() {  # name, command
    local name="$1" status
    shift
    # Not in an "if": there the shell would go on after a command of install.sh that fails.
    set +e
    (set -e; "$@") > "$T/out" 2>&1
    status=$?
    set -e
    [ $status != 0 ] || { echo "not ok - $name: did not fail" >&2; exit 1; }
    ok "$name: fails ($(grep . "$T/out" | tail -n 1))"
}

# The board runs 7.3.10+ of a first build and has the modules of 6.18.70+ as well.
mkdir -p "$MODDIR/6.18.70+/updates" "$MODDIR/7.3.10+/updates"
echo other > "$MODDIR/6.18.70+/updates/ax_osal.ko"
echo first > "$MODDIR/7.3.10+/updates/ax_osal.ko"
echo "updates/ax_osal.ko:" > "$MODDIR/7.3.10+/modules.dep"
before="$(state)"

echo "# another release, and depmod fails"
touch "$T/depmod-fails"
fails "modules of 7.4.1+" install_modules "$(build_of 7.4.1+ new)"
is "$(state)" "$before" "the board is as before"

echo "# the same release from another build, and depmod fails"
fails "modules of 7.3.10+" install_modules "$(build_of 7.3.10+ second)"
is "$(on_board 7.3.10+)" first "the modules of the first build are there"
is "$(state)" "$before" "the board is as before"
rm "$T/depmod-fails"

echo "# the same release, and the copy to the board is damaged"
touch "$T/push-damages"
fails "modules of 7.3.10+" install_modules "$(build_of 7.3.10+ second)"
is "$(state)" "$before" "the board is as before"
rm "$T/push-damages"

echo "# the backup, then the same release from another build"
mkdir "$T/backup"
backup_modules "$T/backup"
is "$(tar -xOf "$T/backup/modules-7.3.10+.tar" 7.3.10+/updates/ax_osal.ko)" first \
    "the backup has the modules of the kernel that runs"
install_modules "$(build_of 7.3.10+ second)"
is "$(on_board 7.3.10+)" second "the modules of the second build are there"
is "$(on_board 6.18.70+)" other "those of 6.18.70+ stay"
is "$(find "$MODDIR" "$TMP" -mindepth 1 -maxdepth 1 -printf '%f\n' | sort | tr '\n' ' ')" \
    "6.18.70+ 7.3.10+ " "nothing is left over"

echo "# another release"
install_modules "$(build_of 7.4.1+ new)"
is "$(on_board 7.4.1+)" new "the modules of 7.4.1+ are there"
is "$(on_board 7.3.10+)" second "those of 7.3.10+ stay"

echo "# restore, from the stock system, which has no depmod for this"
cp "$T/pc/build/second/lib/modules/7.3.10+/updates/ax_osal.ko" "$T/backup/12-dtb.img"
cp "$T/backup/12-dtb.img" "$T/backup/14-kernel.img"
(cd "$T/backup" && sha256sum ./*.img ./modules-*.tar > SHA256SUMS)
touch "$T/depmod-fails"
SYSTEM=stock
restore_modules "$T/backup/modules-7.3.10+.tar"
is "$(on_board 7.3.10+)" first "the modules of the first build are back"
is "$(cat "$MODDIR/7.3.10+/modules.dep")" "updates/ax_osal.ko:" "with their modules.dep"
is "$(on_board 7.4.1+)" new "those of 7.4.1+ stay"

echo "# a backup that has lost the modules that its SHA256SUMS names"
need_image() { :; }   # the images of this test are no images
check_backup "$T/backup"
is "$MODULES" modules-7.3.10+.tar "a good backup passes, with its modules to write"
mkdir "$T/lost" "$T/adb"
cp "$T/backup/12-dtb.img" "$T/backup/14-kernel.img" "$T/backup/SHA256SUMS" "$T/lost/"
fails "the check of the backup" check_backup "$T/lost"
printf '#!/bin/sh\necho "$*" >> "%s"\nexit 1\n' "$T/adb/calls" > "$T/adb/adb"
chmod +x "$T/adb/adb"
touch "$T/adb/calls"
fails "restore of that backup" env PATH="$T/adb:$PATH" "$INSTALL" restore "$T/lost"
is "$(wc -l < "$T/adb/calls")" 0 "nothing went to the board"

echo "# a backup from before the modules were saved"
mkdir "$T/old"
cp "$T/backup/12-dtb.img" "$T/backup/14-kernel.img" "$T/old/"
(cd "$T/old" && sha256sum 12-dtb.img 14-kernel.img > SHA256SUMS)
check_backup "$T/old"
is "$MODULES" "" "it passes, with no modules to write"
cp "$T/backup/modules-7.3.10+.tar" "$T/old/"
fails "modules that SHA256SUMS does not name" check_backup "$T/old"
rm -f "$T/old/modules-7.3.10+.tar"
(cd "$T/old" && sha256sum 14-kernel.img > SHA256SUMS)
fails "an image that SHA256SUMS does not name" check_backup "$T/old"
(cd "$T/old" && sha256sum 12-dtb.img 14-kernel.img > SHA256SUMS && rm -f 12-dtb.img)
fails "an image that is gone" check_backup "$T/old"

echo "# a backup with a damaged file"
chmod u+w "$T/backup/modules-7.3.10+.tar"
echo damaged >> "$T/backup/modules-7.3.10+.tar"
fails "the check of the backup" check_backup "$T/backup"
before="$(state)"
fails "damaged modules of a backup" put_modules "$TMP/none.tar" 0 7.3.10+ as-is
is "$(state)" "$before" "the board is as before"

# The Debian that "install" puts on the board has the modules of the kernel that it writes.
mkdir -p "$T/root/usr/lib/modules/7.3.10+" "$T/other/usr/lib/modules/6.18.70+" \
    "$T/half/usr/lib/modules/7.3.10+/updates"
touch "$T/root/usr/lib/modules/7.3.10+/modules.dep" "$T/other/usr/lib/modules/6.18.70+/modules.dep"
for d in root other half; do tar -cf "$T/$d.tar" -C "$T/$d" .; done
check_rootfs "$T/root.tar" 7.3
ok "a Debian with the modules of 7.3.10+ passes for the 7.3 kernel"
fails "a Debian with the modules of 6.18.70+ only, for the 7.3 kernel" check_rootfs "$T/other.tar" 7.3
fails "a Debian whose modules of 7.3.10+ have no modules.dep" check_rootfs "$T/half.tar" 7.3
fails "a Debian with the modules of 7.3.10+, for a 7.30 kernel" check_rootfs "$T/root.tar" 7.30
fails "a Debian that is not there" check_rootfs "$T/none.tar" 7.3

echo "# $tests tests passed"
