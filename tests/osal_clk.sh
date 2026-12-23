#!/usr/bin/env bash
# osal_clk.sh — Test how the OSAL of kernel/7.3 stops a clock, without a board.
#
# Usage: tests/osal_clk.sh [FILE]
#
# Builds kernel/7.3/axera_osal/osal_clk.c (or FILE) as it is for the computer and runs it.
# tests/osal_clk/kmock.h stands for the kernel's headers, and tests/osal_clk/test.c plays the
# driver, the interrupts and the workqueue.
set -euo pipefail

TOP="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$(realpath "${1:-$TOP/kernel/7.3/axera_osal/osal_clk.c}")"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

# Every header of the kernel that the file asks for is the one header of the test.
grep -o '^#include <[^>]*>' "$SRC" | sed 's/.*<//; s/>//' | while read -r header; do
    mkdir -p "$T/$(dirname "$header")"
    echo '#include "kmock.h"' > "$T/$header"
done
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$T" -I"$TOP/tests/osal_clk" -DOSAL_CLK_C="\"$SRC\"" -o "$T/test" "$TOP/tests/osal_clk/test.c"
"$T/test"
