#!/usr/bin/env bash
# llm630.sh — The command "llm630", which runs a program in the container with the compiler and
# libraries of the board's Debian 13. In bash and zsh:
#
#   source apps/llm630.sh
#   llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
#   llm630 cmake --build build/camera_detect
#
# It works in every directory of the repository. CMake gets the toolchain file by itself. adb in
# the container uses the adb server of this computer, so the board needs no further setup.
# Scripts can run this file instead: apps/llm630.sh cmake ...

LLM630_DIR="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")/.." && pwd -P)"

llm630() (
    image=llm630-rootfs-builder
    if [ $# -eq 0 ]; then
        echo "usage: llm630 COMMAND [ARGUMENT...]    # for example: llm630 cmake --build build/NAME" >&2
        exit 2
    fi
    here="$(pwd -P)"
    case "$here/" in
        "$LLM630_DIR"/*) ;;
        *) echo "llm630: run it in $LLM630_DIR" >&2; exit 2 ;;
    esac
    docker image inspect "$image" > /dev/null 2>&1 ||
        echo "llm630: making the container image; this takes some minutes" >&2
    docker build -q -t "$image" "$LLM630_DIR/rootfs" > /dev/null || exit
    # Only a server on this computer reaches the USB port.
    if command -v adb > /dev/null; then adb start-server > /dev/null 2>&1; fi
    tty=
    if [ -t 0 ] && [ -t 1 ]; then tty=-t; fi
    exec docker run --rm --init -i ${tty:+"$tty"} --network host -u "$(id -u):$(id -g)" \
        -e HOME=/tmp -e TERM -e CMAKE_TOOLCHAIN_FILE="$LLM630_DIR/cmake/aarch64-toolchain.cmake" \
        -v "$LLM630_DIR:$LLM630_DIR" -w "$here" "$image" "$@"
)

if [ -n "${BASH_VERSION:-}" ] && [ "${BASH_SOURCE[0]}" = "$0" ]; then
    llm630 "$@"
fi
