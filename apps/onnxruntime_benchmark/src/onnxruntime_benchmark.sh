#!/usr/bin/env bash
# onnxruntime_benchmark.sh — Runs ONNX Runtime's benchmark, onnxruntime_perf_test, with the
# models next to this script and prints one line per model. The models run on the NPU, with
# the execution provider next to this script (libaxera_ep.so).
#
# Usage: onnxruntime_benchmark.sh [--device npu|cpu] [--threads N] [--runs N] [MODEL.onnx...]
#   --device   npu (default): the models that models/build.sh has compiled (NAME-npu2.onnx,
#              which names NAME-npu2.axmodel). cpu: the models as they are before that
#   --threads  threads of the CPU, for what does not run on the NPU (default: 2, one per core)
#   --runs     measured runs, after one that is not measured (default: 10)
#   MODEL      default: every model for the device next to this script
#
# For other options run the benchmark itself: onnxruntime_perf_test -h
# For the tests on the PC: PERF_TEST is the command to run instead of onnxruntime_perf_test,
# EP_LIBRARY the execution provider.
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
EP=AxeraExecutionProvider
read -r -a perf_test <<< "${PERF_TEST:-onnxruntime_perf_test}"
library="${EP_LIBRARY:-$DIR/libaxera_ep.so}"
device=npu
threads=2
runs=10
models=()
while [ $# -gt 0 ]; do
    case "$1" in
        --device) device="${2:?}"; shift ;;
        --threads) threads="${2:?}"; shift ;;
        --runs) runs="${2:?}"; shift ;;
        -h | --help) sed -n '2,/^set/p' "$0" | grep '^#' | cut -c3-; exit 0 ;;
        -*) echo "unknown option: $1 (see --help)" >&2; exit 2 ;;
        *) models+=("$1") ;;
    esac
    shift
done
case "$device" in
    npu)
        [ -e "$library" ] || { echo "no $library" >&2; exit 1; }
        options=(--plugin_ep_libs "axera|$library" --plugin_eps "$EP")
        ;;
    cpu) options=() ;;
    *) echo "unknown device: $device (npu or cpu)" >&2; exit 2 ;;
esac
if [ ${#models[@]} -eq 0 ]; then
    for model in "$DIR"/*.onnx; do
        case "$device:$model" in
            npu:*-npu[12].onnx) models+=("$model") ;;
            npu:* | cpu:*-npu[12].onnx) ;;
            cpu:*) [ -e "$model" ] && models+=("$model") ;;
        esac
    done
    [ ${#models[@]} -gt 0 ] || { echo "no models for $device in $DIR" >&2; exit 1; }
fi
command -v "${perf_test[0]}" > /dev/null || {
    echo "no ${perf_test[0]}: the root file system needs ONNX Runtime (rootfs/build.sh)" >&2
    exit 1
}

printf '%-48s %11s %10s %10s\n' "model ($device)" 'session ms' 'first ms' 'avg ms'
status=0
for model in "${models[@]}"; do
    name="$(basename "$model" .onnx)"
    extra=()
    case "$name" in
        # Before it is compiled, its picture has no fixed size; 300 x 300 like the SSD MobileNet
        # v1 of coral-dev. The model itself scales every picture to that size first.
        ssd_mobilenet_v1_12) extra=(--data_shape 'inputs:[1,300,300,3]') ;;
    esac
    # -I: the benchmark makes the input itself
    if ! out="$("${perf_test[@]}" -I -m times -r "$runs" -x "$threads" "${options[@]}" \
                "${extra[@]}" "$model" 2>&1)"
    then
        tail -5 <<< "$out" >&2
        printf '%-48s %s\n' "$name" FAILED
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
            if (!found) { printf "%-48s %s\n", name, "NO RESULT"; exit 1 }
            printf "%-48s %11.1f %10.1f %10.2f\n", name, session, first, average
        }' <<< "$out" || status=1
done
exit "$status"
