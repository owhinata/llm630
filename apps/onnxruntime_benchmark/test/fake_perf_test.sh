#!/usr/bin/env bash
# fake_perf_test.sh — Stands for onnxruntime_perf_test in script_test.sh: prints FAKE_RESULT,
# whatever its arguments are.
printf '%s\n' "${FAKE_RESULT:-}"
