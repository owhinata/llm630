#!/usr/bin/env bash
# build.sh — Build programs for the board's Debian 13, in the container of rootfs/.
#
# Usage: apps/build.sh [DIR...]     # default: apps/*; result: build/<name of DIR>/board
#   Needs Axera's SDK once: kernel/6.18/build.sh sdk
set -euo pipefail

TOP="$(cd "$(dirname "$0")/.." && pwd)"
IMG=llm630-rootfs-builder

if [ $# -eq 0 ]; then
    for f in "$TOP"/apps/*/CMakeLists.txt; do set -- "$@" "$(dirname "$f")"; done
fi
docker build -q -t "$IMG" "$TOP/rootfs" > /dev/null
for dir in "$@"; do
    dir="$(realpath "$dir")" out="build/$(basename "$dir")"
    docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$TOP:$TOP" -w "$TOP" "$IMG" sh -ec "
        cmake -G Ninja -S '$dir' -B '$out' \
            -DCMAKE_TOOLCHAIN_FILE='$TOP/cmake/aarch64-toolchain.cmake'
        cmake --build '$out'
        rm -rf '$out/board'
        cmake --install '$out' --prefix '$out/board'"
done
