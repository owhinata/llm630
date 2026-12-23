#!/usr/bin/env bash
# build.sh — Make the Debian 13 root file system of the LLM630 Compute Kit.
#
# Usage: [SSH_KEY=FILE] rootfs/build.sh     # result: build/rootfs/rootfs.tar
#   Needs the results of kernel/7.3/build.sh: Axera's modules and the SDK's libraries.
#   SSH_KEY is the public key that may log in as debian (default ~/.ssh/llm630.pub, which
#   is made when it does not exist).
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
TOP="$(dirname "$DIR")"
OUT="$TOP/build/rootfs"
KERNEL=7.3                    # the kernel that install.sh install writes; see VERSION there
MODULES="$TOP/build/kernel-$KERNEL/modules/lib/modules"
SDK="$TOP/kernel/$KERNEL/work/axera-sdk"
IMG=llm630-rootfs-builder

if [ $# -ne 0 ]; then
    sed -n '2,/^set/p' "$0" | grep '^#' >&2
    exit 1
fi
if [ -z "${SSH_KEY:-}" ]; then
    SSH_KEY="$HOME/.ssh/llm630.pub"
    # Without a passphrase, like the other ways into the board
    [ -e "$SSH_KEY" ] || ssh-keygen -q -t ed25519 -N '' -C llm630 -f "${SSH_KEY%.pub}"
fi
for f in "$MODULES" "$SDK" "$SSH_KEY"; do
    [ -e "$f" ] || { echo "missing: $f (see the start of $0)" >&2; exit 1; }
done
# A private key must not get into the image.
grep -qE '^(ssh|ecdsa|sk)-' "$SSH_KEY" || { echo "not a public key: $SSH_KEY" >&2; exit 1; }

# Everything that does not come from Debian
rm -rf "$OUT/add" && mkdir -p "$OUT/add"/{usr/lib/modules,opt/axera/lib,etc/ssh/authorized_keys.d}
cp -r "$DIR/files/." "$OUT/add/"
cp -r "$MODULES/." "$OUT/add/usr/lib/modules/"
rm -f "$OUT"/add/usr/lib/modules/*/build   # link to the source on this computer
cp "$SDK"/lib/*.so "$OUT/add/opt/axera/lib/"
(
    cd "$TOP"
    # The SDK whose libraries go into Debian, also when build/gst_axera remembers another one
    apps/llm630.sh cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera -DAX_SDK_DIR:PATH="$SDK"
    apps/llm630.sh cmake --build build/gst_axera
    apps/llm630.sh cmake --install build/gst_axera --prefix "$OUT/add"
    # ONNX Runtime and onnxruntime_perf_test; built only the first time
    apps/llm630.sh cmake -G Ninja -S rootfs/onnxruntime -B build/onnxruntime
    apps/llm630.sh cmake --build build/onnxruntime
    apps/llm630.sh cmake --install build/onnxruntime --prefix "$OUT/add"
)
cp "$SSH_KEY" "$OUT/add/etc/ssh/authorized_keys.d/debian"
chmod -R u=rwX,go=rX "$OUT/add"
tar -cf "$OUT/add.tar" --owner=0 --group=0 --numeric-owner -C "$OUT/add" .

docker build -q -t "$IMG" "$DIR"
# The packages' arm64 programs run in QEMU. Since Linux 6.7 a user namespace can have its own
# binfmt_misc, so nothing needs to be registered on this computer; Docker's default limits
# do not allow making such a namespace.
docker run --rm --cap-add SYS_ADMIN --security-opt seccomp=unconfined \
    --security-opt apparmor=unconfined --security-opt systempaths=unconfined \
    -v "$DIR:/in:ro" -v "$OUT:/out" "$IMG" \
    unshare --user --map-users=0:0:65536 --map-groups=0:0:65536 --mount --pid --fork \
    bash /in/in-container.sh "$(id -u):$(id -g)"
rm -rf "$OUT/add" "$OUT/add.tar"
ls -lh "$OUT"
