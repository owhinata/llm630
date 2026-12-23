#!/usr/bin/env bash
# osal_clk.sh — Test how the OSAL stops a clock, without a board.
#
# Usage: tests/osal_clk.sh [FILE]...
#
# Builds each osal_clk.c of kernel/*/axera_osal (or each FILE) as it is for the computer and
# runs it. tests/osal_clk/kmock.h stands for the kernel's headers, and tests/osal_clk/test.c
# plays the driver, the interrupts and the workqueue.
set -euo pipefail

TOP="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -gt 0 ] || set -- "$TOP"/kernel/*/axera_osal/osal_clk.c
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

for file; do
    src="$(realpath "$file")"
    echo "# ${src#"$TOP"/}"
    rm -rf "$T/linux"
    # Every header of the kernel that the file asks for is the one header of the test.
    grep -o '^#include <[^>]*>' "$src" | sed 's/.*<//; s/>//' | while read -r header; do
        mkdir -p "$T/$(dirname "$header")"
        echo '#include "kmock.h"' > "$T/$header"
    done
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -fno-sanitize-recover=all -I"$T" -I"$TOP/tests/osal_clk" -DOSAL_CLK_C="\"$src\"" \
        -o "$T/test" "$TOP/tests/osal_clk/test.c"
    "$T/test"
done
