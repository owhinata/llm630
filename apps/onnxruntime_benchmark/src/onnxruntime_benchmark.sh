#!/usr/bin/env bash
# onnxruntime_benchmark.sh — Runs ONNX Runtime's benchmark, onnxruntime_perf_test, with the
# models next to this script and prints one line per model. The models run on the CPU.
#
# Usage: onnxruntime_benchmark.sh [--threads N] [--runs N] [MODEL.onnx...]
#   --threads  threads (default: 2, one per core)
#   --runs     measured runs, after one that is not measured (default: 10)
#   MODEL      default: every model next to this script
#
# For other options run the benchmark itself: onnxruntime_perf_test -h
# PERF_TEST is the command to run instead of onnxruntime_perf_test (for the test in QEMU).
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
read -r -a perf_test <<< "${PERF_TEST:-onnxruntime_perf_test}"
threads=2
runs=10
models=()
while [ $# -gt 0 ]; do
    case "$1" in
        --threads) threads="${2:?}"; shift ;;
        --runs) runs="${2:?}"; shift ;;
        -h | --help) sed -n '2,/^set/p' "$0" | grep '^#' | cut -c3-; exit 0 ;;
        -*) echo "unknown option: $1 (see --help)" >&2; exit 2 ;;
        *) models+=("$1") ;;
    esac
    shift
done
[ ${#models[@]} -gt 0 ] || models=("$DIR"/*.onnx)
command -v "${perf_test[0]}" > /dev/null || {
    echo "no ${perf_test[0]}: the root file system needs ONNX Runtime (rootfs/build.sh)" >&2
    exit 1
}

printf '%-40s %11s %10s %10s\n' model 'session ms' 'first ms' 'avg ms'
status=0
for model in "${models[@]}"; do
    name="$(basename "$model" .onnx)"
    extra=()
    case "$name" in
        # Its picture has no fixed size; 300 x 300 like the SSD MobileNet v1 of coral-dev. The
        # model itself scales every picture to that size first.
        ssd_mobilenet_v1_*) extra=(--data_shape 'inputs:[1,300,300,3]') ;;
    esac
    # -I: the benchmark makes the input itself
    if ! out="$("${perf_test[@]}" -I -m times -r "$runs" -x "$threads" "${extra[@]}" "$model" 2>&1)"
    then
        tail -5 <<< "$out" >&2
        printf '%-40s %s\n' "$name" FAILED
        status=1
        continue
    fi
    # Session creation time cost: 0.31 s / First inference time cost: 95 ms /
    # Average inference time cost total: 88.52 ms
    awk -v name="$name" '
        /^Session creation time cost:/ { session = $5 * 1000 }
        /^First inference time cost:/ { first = $5 }
        /^Average inference time cost total:/ { average = $6; found = 1 }
        END {
            if (!found) { printf "%-40s %s\n", name, "NO RESULT"; exit 1 }
            printf "%-40s %11.1f %10.1f %10.2f\n", name, session, first, average
        }' <<< "$out" || status=1
done
exit "$status"
