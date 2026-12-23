#!/usr/bin/env bash
# osal_clk.sh — Test how the OSAL stops a clock, without a board.
#
# Usage: tests/osal_clk.sh [FILE]...
#
# Builds each osal_clk.c of kernel/*/axera_osal (or each FILE) as it is for the computer and
# runs it. tests/osal_clk/kmock.h stands for the kernel's headers, and tests/osal_clk/test.c
# plays the driver, the interrupts and the workqueue.
#
# Each file is tested twice. With CONFIG_PREEMPT_COUNT the kernel can tell a caller that holds a
# spinlock from one that may sleep (kernel/7.3 is configured so); without it, it cannot
# (kernel/6.18). The file is the same for both, and so are the tests.
#
# tests/osal_clk/count.c then runs several devices at once, each on its own thread, under the
# thread sanitizer: the counters of the module are for all devices.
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
    for option in -DCONFIG_PREEMPT_COUNT=1 -UCONFIG_PREEMPT_COUNT; do
        flags=(-std=gnu11 -O1 -g -Wall -Wextra -Werror -pthread -I"$T" -I"$TOP/tests/osal_clk"
            -DOSAL_CLK_C="\"$src\"" "$option")
        cc "${flags[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all \
            -o "$T/test" "$TOP/tests/osal_clk/test.c"
        "$T/test"
        cc "${flags[@]}" -fsanitize=thread -o "$T/count" "$TOP/tests/osal_clk/count.c"
        # The thread sanitizer of GCC 13 stops with "unexpected memory mapping" where the
        # kernel loads a program at a random address, so this program is loaded at a fixed one.
        # It takes less than a second; threads that wait for each other without end fail it.
        timeout 120 setarch "$(uname -m)" -R "$T/count"
    done
done
