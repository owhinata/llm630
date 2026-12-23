#!/usr/bin/env bash
# script_test.sh — Checks what onnxruntime_benchmark.sh does with a model that is not for the
# device, and with a result of the benchmark that is not complete. It needs neither a board nor
# ONNX Runtime: fake_perf_test.sh stands for the benchmark.
#
# Usage: script_test.sh
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
SCRIPT="$DIR/../src/onnxruntime_benchmark.sh"
export PERF_TEST="$DIR/fake_perf_test.sh"
export EP_LIBRARY="$DIR/stub.axmodel"   # the script only asks whether the file is there
SESSION='Session creation time cost: 0.25 s'
FIRST='First inference time cost: 7 ms'
AVERAGE='Average inference time cost total: 1.500000 ms'
failed=0

# check NAME STATUS PATTERN COMMAND...: the command must end with STATUS and print PATTERN
check() {
    local name="$1" status="$2" pattern="$3" out code=0
    shift 3
    out="$("$@" 2>&1)" || code=$?
    if [ "$code" -eq "$status" ] && grep -q -E -- "$pattern" <<< "$out"; then
        echo "ok      $name"
    else
        echo "FAILED  $name: status $code, not $status, or no \"$pattern\" in:"
        echo "$out"
        failed=1
    fi
}

# A model that is not for the device stops the script before the benchmark runs: with a
# benchmark that is not there, the status would be 1.
check 'a model that is not compiled, on the NPU' 2 'plain.onnx is not compiled for the NPU' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" "$DIR/plain.onnx"
check 'a compiled model on the CPU' 2 'stub.onnx has a node EPContext' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" --device cpu "$DIR/stub.onnx"
# Only the nodes count: described.onnx has the words in its description, and nodes for the CPU.
check 'a model that only says the words, on the NPU' 2 \
    'described.onnx is not compiled for the NPU' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" "$DIR/described.onnx"
check 'a model that only says the words, on the CPU' 0 '^described +250\.0 +7\.0 +1\.50$' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST"$'\n'"$AVERAGE" \
    "$SCRIPT" --device cpu "$DIR/described.onnx"
# other.onnx is compiled for another execution provider, and names this one in its description.
check 'a model for another provider, on the NPU' 2 'other.onnx is not compiled for the NPU' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" "$DIR/other.onnx"
check 'a model for another provider, on the CPU' 2 'other.onnx has a node EPContext' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" --device cpu "$DIR/other.onnx"
check 'a file that is not a model' 2 'stub.axmodel is not an ONNX model' \
    env PERF_TEST=/nowhere/perf_test "$SCRIPT" "$DIR/stub.axmodel"
check 'one of two models is not compiled' 2 'plain.onnx is not compiled for the NPU' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST"$'\n'"$AVERAGE" \
    "$SCRIPT" "$DIR/stub.onnx" "$DIR/plain.onnx"
check 'a model that is not there' 2 'no .*/nothing.onnx' "$SCRIPT" "$DIR/nothing.onnx"

check 'a complete result' 0 '^stub +250\.0 +7\.0 +1\.50$' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST"$'\n'"$AVERAGE" "$SCRIPT" "$DIR/stub.onnx"
check 'a model for the CPU' 0 '^plain +250\.0 +7\.0 +1\.50$' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST"$'\n'"$AVERAGE" \
    "$SCRIPT" --device cpu "$DIR/plain.onnx"
check 'a large number' 0 '^stub +21885700000\.0 +7\.0 +1\.50$' \
    env FAKE_RESULT='Session creation time cost: 2.18857e+07 s'$'\n'"$FIRST"$'\n'"$AVERAGE" \
    "$SCRIPT" "$DIR/stub.onnx"
check 'only the average' 1 '^stub +NO RESULT$' env FAKE_RESULT="$AVERAGE" "$SCRIPT" "$DIR/stub.onnx"
check 'no first run' 1 '^stub +NO RESULT$' \
    env FAKE_RESULT="$SESSION"$'\n'"$AVERAGE" "$SCRIPT" "$DIR/stub.onnx"
check 'no average' 1 '^stub +NO RESULT$' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST" "$SCRIPT" "$DIR/stub.onnx"
check 'another unit' 1 '^stub +NO RESULT$' \
    env FAKE_RESULT='Session creation time cost: 0.25 ms'$'\n'"$FIRST"$'\n'"$AVERAGE" \
    "$SCRIPT" "$DIR/stub.onnx"
check 'not a number' 1 '^stub +NO RESULT$' \
    env FAKE_RESULT="$SESSION"$'\n''First inference time cost: nan ms'$'\n'"$AVERAGE" \
    "$SCRIPT" "$DIR/stub.onnx"
check 'no unit' 1 '^stub +NO RESULT$' \
    env FAKE_RESULT="$SESSION"$'\n'"$FIRST"$'\n''Average inference time cost total: 1.5' \
    "$SCRIPT" "$DIR/stub.onnx"

[ "$failed" -eq 0 ] && echo 'the script does what it should'
exit "$failed"
