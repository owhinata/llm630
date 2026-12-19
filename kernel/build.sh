#!/usr/bin/env bash
# build.sh — Rebuild the LLM630 Compute Kit's stock 4.19.125 kernel from source.
#
# Usage: kernel/build.sh [fetch|prepare|config|kernel|install|all|shell]
#   fetch    Download and verify Linux, M5Stack's patches and the compiler (kernel/dl)
#   prepare  Unpack and patch the source (kernel/work/linux); replaces an existing tree
#   config   Create kernel/work/linux/.config as M5Stack's makefile does
#   kernel   Build Image, modules and the board's DTB
#   install  Collect the results in kernel/out
#   all      Everything above (default)
#   shell    Open a shell in the build container
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=versions.env
. "$DIR/versions.env"
DL="$DIR/dl" WORK="$DIR/work" OUT="$DIR/out"
SRC="$WORK/linux" M5="$WORK/module_kit_linux" TC="$WORK/toolchain"
IMG=llm630-kernel-builder
DTB=m5stack-ax630c-lite
JOBS="${JOBS:-$(nproc)}"

run() {
    local tty=()
    if [ -t 0 ] && [ -t 1 ]; then tty=(-t); fi
    docker run --rm -i "${tty[@]}" -u "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$DIR:$DIR" -w "$SRC" "$IMG" "$@"
}

# -fcommon: 4.19's dtc defines yylloc twice, which GCC 10 and later reject by default.
kmake() {
    run make ARCH=arm64 CROSS_COMPILE="$TC/bin/aarch64-none-linux-gnu-" \
        HOSTCFLAGS="-Wall -O2 -fomit-frame-pointer -std=gnu89 -fcommon" "$@"
}

download() {  # url file sum-tool expected
    if ! echo "$4  $2" | "$3" -c --status 2>/dev/null; then
        curl -fL --retry 5 -C - -o "$2" "$1"
        echo "$4  $2" | "$3" -c
    fi
}

case "${1:-all}" in
    fetch)
        mkdir -p "$DL"
        download "$LINUX_URL" "$DL/linux-$LINUX_VERSION.tar.xz" sha256sum "$LINUX_SHA256"
        download "$TOOLCHAIN_URL" "$DL/$TOOLCHAIN_NAME.tar.xz" md5sum "$TOOLCHAIN_MD5"
        [ -d "$DL/module_kit_linux.git" ] ||
            git clone -q --bare "$M5_LINUX_REPO" "$DL/module_kit_linux.git"
        git -C "$DL/module_kit_linux.git" cat-file -e "$M5_LINUX_COMMIT^{commit}"
        ;;
    prepare)
        rm -rf "$SRC" "$M5"
        mkdir -p "$SRC" "$M5"
        tar -xJf "$DL/linux-$LINUX_VERSION.tar.xz" -C "$SRC" --strip-components=1
        git -C "$DL/module_kit_linux.git" archive "$M5_LINUX_COMMIT" | tar -x -C "$M5"
        cp "$M5"/linux-dts/* "$SRC/arch/arm64/boot/dts/"
        for p in "$M5"/patches/*.patch; do
            echo "Applying $(basename "$p")"
            patch -p1 -s -d "$SRC" < "$p"
        done
        if [ ! -x "$TC/bin/aarch64-none-linux-gnu-gcc" ]; then
            rm -rf "$TC" && mkdir -p "$TC"
            tar -xJf "$DL/$TOOLCHAIN_NAME.tar.xz" -C "$TC" --strip-components=1
        fi
        ;;
    config)
        docker build -q -t "$IMG" "$DIR/docker"
        # Same order as M5Stack's makefile: later files override earlier ones.
        cfg="$SRC/arch/arm64/configs"
        cat "$cfg/axera_AX630C_emmc_arm64_k419_defconfig" "$M5/fragment-03-systemd.config" \
            "$M5/linux-disable.config" "$M5/linux-enable-m5stack.config" \
            > "$cfg/m5stack_AX630C_emmc_arm64_k419_defconfig"
        kmake -s m5stack_AX630C_emmc_arm64_k419_defconfig
        ;;
    kernel)
        kmake -j"$JOBS" Image modules
        kmake "$DTB.dtb"
        ;;
    install)
        rm -rf "$OUT" && mkdir -p "$OUT"
        cp "$SRC/arch/arm64/boot/Image" "$SRC/arch/arm64/boot/dts/$DTB.dtb" \
            "$SRC/System.map" "$SRC/Module.symvers" "$OUT/"
        cp "$SRC/.config" "$OUT/config"
        kmake -s INSTALL_MOD_PATH="$OUT/modules" modules_install
        ;;
    shell) run bash ;;
    all) for s in fetch prepare config kernel install; do "$0" "$s"; done ;;
    *) sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1 ;;
esac
