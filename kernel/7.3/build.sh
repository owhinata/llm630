#!/usr/bin/env bash
# build.sh — Build Linux 7.3 for the LLM630 Compute Kit, and prepare the SDK for the apps.
#
# Usage: kernel/7.3/build.sh [fetch|prepare|config|kernel|sdk|axera|install|sign|all|shell]
#   fetch    Download the compiler, the kernel, the Wi-Fi driver and the signing tools
#   prepare  Put this board's files into the source (work/linux-7.3); drops local changes
#   config   Create .config and check that every option in llm630.config took effect
#   kernel   Build Image, modules and the board's DTB
#   sdk      Extract the headers and libraries of Axera's SDK for the apps
#   axera    Build Axera's drivers for this kernel from the objects in their SDK
#            (dl/AX620E_SDK_V3.0.0_*.tgz, see README.md)
#   install  Collect the results in build/kernel-7.3
#   sign     Compress and sign Image and DTB for the kernel and dtb partitions
#   all      Everything above (default)
#   shell    Open a shell in the build container
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=versions.env
. "$DIR/versions.env"
DL="$DIR/dl" WORK="$DIR/work" OUT="$(realpath -m "$DIR/../../build/kernel-7.3")"
SRC="$WORK/linux-7.3" ESP="$WORK/esp-hosted" TC="$WORK/$(basename "$TOOLCHAIN_URL" .tar.xz)" TOOLS="$WORK/axera-tools"
IMG=llm630-kernel-builder
DTB=m5stack-llm630-compute-kit
JOBS="${JOBS:-$(nproc)}"
# onekvm's changes to these files do not fit 7.3. patches/0003 has them in the form for 7.3,
# but for the comment in drd.c.
CONFLICTS=(arch/arm64/Kconfig.platforms arch/arm64/boot/dts/Makefile drivers/clk/Kconfig
    drivers/i2c/busses/i2c-designware-platdrv.c drivers/input/touchscreen/hynitron-cst816x.c
    drivers/misc/Makefile drivers/pinctrl/Kconfig drivers/usb/dwc3/drd.c)

run() {
    local tty=()
    mkdir -p "$OUT"   # else Docker makes it, owned by root
    if [ -t 0 ] && [ -t 1 ]; then tty=(-t); fi
    docker run --rm -i "${tty[@]}" -u "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$DIR:$DIR" -v "$OUT:$OUT" -w "$SRC" "$IMG" "$@"
}

kmake() {
    run make ARCH=arm64 CROSS_COMPILE="$TC/bin/aarch64-none-linux-gnu-" "$@"
}

checkout() {  # repo commit dir
    if [ ! -d "$3/.git" ]; then
        git init -q "$3"
        git -C "$3" remote add origin "$1"
    fi
    git -C "$3" cat-file -e "$2^{commit}" 2>/dev/null ||
        git -C "$3" fetch -q --depth 1 origin "$2"
}

# The same format as the 4.19 images; see sign() in ../4.19/build.sh.
sign() {  # input output
    local t="$TOOLS/tmp"
    mkdir -p "$t" && cp "$1" "$t/img"
    run "$TOOLS/ax_gzip" -9 "$t/img" > /dev/null
    run python3 "$TOOLS/imgsign/sec_boot_AX620E_sign.py" -i "$t/img.axgzip" -o "$2" \
        -pub "$TOOLS/imgsign/public.pem" -prv "$TOOLS/imgsign/private.pem" \
        -cap 0x54FAFE -key_bit 2048
    rm -rf "$t"
}

case "${1:-all}" in
    fetch)
        mkdir -p "$DL" "$WORK"
        if [ ! -x "$TC/bin/aarch64-none-linux-gnu-gcc" ]; then
            tar="$DL/$(basename "$TOOLCHAIN_URL")"
            [ -f "$tar" ] || { curl -fL --retry 5 -C - -o "$tar.part" "$TOOLCHAIN_URL"; mv "$tar.part" "$tar"; }
            echo "$TOOLCHAIN_SHA256  $tar" | sha256sum -c --quiet
            rm -rf "$TC" "$TC.tmp" && mkdir "$TC.tmp"
            tar -xJf "$tar" -C "$TC.tmp" --strip-components=1
            mv "$TC.tmp" "$TC"
        fi
        [ -d "$DL/module_kit_linux.git" ] ||
            git clone -q --bare "$M5_LINUX_REPO" "$DL/module_kit_linux.git"
        rm -rf "$TOOLS" && mkdir -p "$TOOLS"
        git -C "$DL/module_kit_linux.git" archive "$M5_TOOLS_COMMIT" axera/bin |
            tar -x -C "$TOOLS" --strip-components=2
        checkout "$LINUX_618_REPO" "$LINUX_618_COMMIT" "$SRC"
        for t in "$LINUX_618_BASE:$LINUX_618_BASE_COMMIT" "$LINUX_STABLE_TAG:$LINUX_STABLE_COMMIT"; do
            git -C "$SRC" cat-file -e "${t#*:}^{commit}" 2>/dev/null && continue
            git -C "$SRC" fetch -q --depth 1 --update-shallow "$LINUX_STABLE_REPO" "refs/tags/${t%%:*}"
            [ "$(git -C "$SRC" rev-parse FETCH_HEAD^{commit})" = "${t#*:}" ] ||
                { echo "${t%%:*} is not ${t#*:}" >&2; exit 1; }
            git -C "$SRC" update-ref "refs/tags/${t%%:*}" "${t#*:}"   # keeps it from git gc
        done
        checkout "$ESP_HOSTED_REPO" "$ESP_HOSTED_COMMIT" "$ESP"
        ;;
    prepare)
        # kernel.org's release, then onekvm's changes to its own base release.
        git -C "$SRC" checkout -q -f "$LINUX_STABLE_COMMIT"
        git -C "$SRC" clean -q -fd -e /.config
        git -C "$SRC" diff --quiet "$LINUX_618_BASE_COMMIT" "$LINUX_618_COMMIT" -- Makefile ||
            { echo "onekvm's tree is not $LINUX_618_BASE" >&2; exit 1; }
        echo "$LINUX_STABLE_TAG with onekvm's changes to $LINUX_618_BASE"
        git -C "$SRC" diff --binary "$LINUX_618_BASE_COMMIT" "$LINUX_618_COMMIT" -- . \
            "${CONFLICTS[@]/#/:(exclude)}" | git -C "$SRC" apply --3way --whitespace=nowarn
        wl="$SRC/drivers/net/wireless" esp="$SRC/drivers/net/wireless/esp_hosted_ng"
        rm -rf "$esp" && mkdir -p "$esp"
        git -C "$ESP" archive "$ESP_HOSTED_COMMIT:esp_hosted_ng/host" | tar -x -C "$esp"
        for p in "$DIR"/patches/*.patch; do
            [ -e "$p" ] || continue
            echo "Applying $(basename "$p")"
            patch -p1 -s -d "$SRC" < "$p"
        done
        cp "$DIR/esp_hosted_ng/Kconfig" "$DIR/esp_hosted_ng/Makefile" "$esp/"
        sed -i '/^endif # WLAN/i source "drivers/net/wireless/esp_hosted_ng/Kconfig"' "$wl/Kconfig"
        echo 'obj-$(CONFIG_ESP_HOSTED_NG_SDIO) += esp_hosted_ng/' >> "$wl/Makefile"
        cp "$DIR/$DTB.dts" "$SRC/arch/arm64/boot/dts/axera/"
        echo "dtb-\$(CONFIG_ARCH_AXERA) += $DTB.dtb" >> "$SRC/arch/arm64/boot/dts/axera/Makefile"
        rm -rf "$SRC/llm630-initramfs"
        cp -r "$DIR/initramfs" "$SRC/llm630-initramfs"
        ;;
    config)
        docker build -q -t "$IMG" "$DIR/../docker"
        cat "$SRC/arch/arm64/configs/ax630c_nanokvm_pro_defconfig" "$DIR/llm630.config" \
            > "$SRC/arch/arm64/configs/llm630_defconfig"
        kmake -s llm630_defconfig
        bad=0
        while IFS= read -r line; do
            case "$line" in
                CONFIG_*=n) opt="${line%%=*}"; want="# $opt is not set" ;;
                CONFIG_*=*) opt="${line%%=*}"; want="$line" ;;
                '# CONFIG_'*' is not set') opt="${line#\# }"; opt="${opt%% *}"; want="$line" ;;
                *) continue ;;
            esac
            got="$(grep -E "^(# )?$opt[= ]" "$SRC/.config" || true)"
            # An option that is absent because of its dependencies is also off.
            if [ "$got" != "$want" ] && ! { [ -z "$got" ] && [[ "$want" = '#'* ]]; }; then
                echo "not applied: $want (got: ${got:-nothing})" >&2
                bad=1
            fi
        done < "$DIR/llm630.config"
        exit "$bad"
        ;;
    kernel)
        run "$TC/bin/aarch64-none-linux-gnu-gcc" -O2 -Wall -Wextra -Werror -static -s \
            -o llm630-initramfs/init llm630-initramfs/init.c
        kmake -j"$JOBS" Image modules
        kmake "axera/$DTB.dtb"
        ;;
    sdk)
        sdk="$(ls "$DL"/AX620E_SDK_V3.0.0_*.tgz)"
        echo "$AX_SDK_SHA256  $sdk" | sha256sum -c --quiet
        rm -rf "$WORK/axera-sdk" "$WORK/axera-sdk.tmp" && mkdir -p "$WORK/axera-sdk.tmp"
        tar -xzOf "$sdk" --wildcards '*/package/msp.tar.gz' |
            tar -xz -C "$WORK/axera-sdk.tmp" --wildcards --strip-components=3 --exclude='*.a' \
                'msp/out/arm64_glibc/include/*' 'msp/out/arm64_glibc/lib/*'
        mv "$WORK/axera-sdk.tmp" "$WORK/axera-sdk"
        ;;
    axera)
        sdk="$(ls "$DL"/AX620E_SDK_V3.0.0_*.tgz)"
        echo "$AX_SDK_SHA256  $sdk" | sha256sum -c --quiet
        objs="$WORK/axera-sdk-objects" ax="$WORK/axera_osal"
        if [ ! -d "$objs" ]; then
            rm -rf "$objs.tmp" && mkdir -p "$objs.tmp"
            tar -xzOf "$sdk" --wildcards '*/package/kernel.tar.gz' |
                tar -xz -C "$objs.tmp" --wildcards --strip-components=5 \
                    'kernel/osdrv/out/arm64_glibc_linux-4.19.125/prvdrv/*.o'
            mv "$objs.tmp" "$objs"
        fi
        rm -rf "$ax" && mkdir -p "$ax/offsets"
        cp "$DIR/axera_osal/offsets.c" "$ax/offsets/"
        echo 'obj-m += offsets.o' > "$ax/offsets/Kbuild"
        kmake -s M="$ax/offsets" offsets.o
        run "$TC/bin/aarch64-none-linux-gnu-objcopy" -O binary -j .ax_offsets \
            "$ax/offsets/offsets.o" "$ax/offsets/offsets.bin"
        python3 -I "$DIR/axera_osal/prepare.py" "$objs" "$ax" "$TC/bin/aarch64-none-linux-gnu-" \
            "$ax/offsets/offsets.bin"
        cp "$DIR"/axera_osal/{ax_osal.h,osal_*.c} "$ax/"
        kmake -j"$JOBS" M="$ax" modules
        ;;
    install)
        mkdir -p "$OUT" && rm -rf "${OUT:?}"/*
        cp "$SRC/arch/arm64/boot/Image" "$SRC/arch/arm64/boot/dts/axera/$DTB.dtb" \
            "$SRC/System.map" "$SRC/Module.symvers" "$OUT/"
        cp "$SRC/.config" "$OUT/config"
        kmake -s INSTALL_MOD_PATH="$OUT/modules" modules_install
        kmake -s INSTALL_MOD_PATH="$OUT/modules" M="$WORK/axera_osal" modules_install
        ;;
    sign)
        sign "$OUT/Image" "$OUT/kernel_signed.img"
        sign "$OUT/$DTB.dtb" "$OUT/dtb_signed.img"
        ;;
    shell) run bash ;;
    all) for s in fetch prepare config kernel sdk axera install sign; do "$0" "$s"; done ;;
    *) sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1 ;;
esac
