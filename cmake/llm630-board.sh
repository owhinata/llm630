#!/usr/bin/env bash
# llm630-board.sh — Copies an app to the board and runs it there, with adb. For the targets of
# llm630-board.cmake.
#
# Usage: llm630-board.sh deploy FROM DIR [MODEL [STOCK_MODEL]]
#        llm630-board.sh run DIR COMMAND [PORT]
#        llm630-board.sh test DIR COMMAND PATTERN
set -euo pipefail

# The adb server of the computer is outside of the container.
[ "$(adb get-state 2> /dev/null)" = device ] || {
    echo "no board: connect one with USB; on the computer, 'adb devices' must show one device" >&2
    exit 1
}

deploy() {  # files of the app, directory on the board, model here, stock model on the board
    local from="$1" dir="$2" model="${3:-}" stock="${4:-}"
    adb shell "mkdir -p '$dir'"
    adb push --sync "$from/." "$dir/"   # only what has another time or size
    if [ -n "$model" ]; then
        adb push --sync "$model" "$dir/"
        # What its classes are called, for camera_detect and webrtc_detect
        [ ! -e "$model.names" ] || adb push --sync "$model.names" "$dir/"
    elif [ -n "$stock" ]; then
        # The stock system has models. Its partition is also the one of our Debian.
        adb shell "set -e; cd '$dir'; name='${stock##*/}'
            [ ! -e \"\$name\" ] || exit 0
            echo \"copying the stock model \$name\"
            m=\$(mktemp -d -p /tmp)   # adb sets a TMPDIR that does not exist
            trap 'sudo umount \$m; rmdir \$m' EXIT
            sudo mount /dev/mmcblk0p16 \$m
            rm -rf \"\$name.part\"
            cp -r \"\$m/opt/m5stack/data/$stock\" \"\$name.part\"
            mv \"\$name.part\" \"\$name\""
    fi
}

run() {  # directory on the board, command, port to open on this computer
    local dir="$1" command="$2" port="${3:-}" status=0 tty=-T
    if [ -n "$port" ] && ! adb forward --list | grep -q " tcp:$port "; then
        adb forward "tcp:$port" "tcp:$port" > /dev/null
        # shellcheck disable=SC2064  # the value of now
        trap "adb forward --remove tcp:$port" EXIT
    fi
    [ -z "$port" ] || echo "http://127.0.0.1:$port/"
    # With a terminal on the board, too, Ctrl-C reaches the program there.
    if [ -t 0 ] && [ -t 1 ]; then tty=-t; fi
    adb shell "$tty" "cd '$dir' && $command" || status=$?
    [ "$status" != 130 ] || status=0   # ended with Ctrl-C
    return "$status"
}

run_test() {  # directory on the board, command, pattern (grep -E) that the output must have
    local output status=0
    output="$(adb shell -T "cd '$1' && $2" 2>&1 < /dev/null)" || status=$?
    printf '%s\n' "$output"
    [ "$status" = 0 ] || { echo "exit status $status" >&2; return 1; }
    grep -qE -- "$3" <<< "$output" || { echo "not in the output: $3" >&2; return 1; }
}

case "${1:-}" in
    deploy | run) "$@" ;;
    test) shift; run_test "$@" ;;
    *) sed -n '2,/^set/p' "$0" | grep '^#' | cut -c3- >&2; exit 2 ;;
esac
