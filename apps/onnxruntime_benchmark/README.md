# onnxruntime_benchmark

Measures how long models take on the CPU, with [ONNX Runtime](https://onnxruntime.ai/)'s own benchmark,
`onnxruntime_perf_test`. Library and benchmark are in the [root file system](../../rootfs/README.md); this
directory has the models and a script that runs them all.

The models are those of coral-dev's `litert-benchmark` that the
[ONNX Model Zoo](https://huggingface.co/onnxmodelzoo) has, as float models, before a conversion to axmodel.
The zoo has no MobileNet v1 and no SSD MobileNet v2 for faces.

| Model | Repository in the zoo | Input |
|---|---|---|
| Inception v1 | `inception-v1-12` | 1 × 3 × 224 × 224, float |
| Inception v4 | `inception_v4_Opset17` | 1 × 3 × 299 × 299, float |
| MobileNet v2 1.0 | `mobilenetv2_100_Opset17` | 1 × 3 × 224 × 224, float |
| SSD MobileNet v1 (COCO) | `ssd_mobilenet_v1_12` | 1 × 300 × 300 × 3, 8 bits (the model takes any size and scales it to this one) |

They are not the files of coral-dev: those are TensorFlow Lite models quantized to 8 bits, with other weights.
Only the architectures are the same.

## Build and run

[Build and run an app](../../README.md#build-and-run-an-app) explains the commands. The first `cmake`
downloads the models (242 MB).

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/onnxruntime_benchmark -B build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target run   # copy to the board, run all models
llm630 ctest --test-dir build/onnxruntime_benchmark             # -LE board: only the test in QEMU
```

On the board, in `/home/debian/work/onnxruntime_benchmark`:

```bash
./onnxruntime_benchmark.sh                                     # all models, 2 threads, 10 runs
./onnxruntime_benchmark.sh --threads 1 --runs 50 mobilenetv2_100_Opset17.onnx
```

It prints one line per model: the time to make the session, the first run and the average of the runs after it,
in ms.
For everything else run the benchmark itself; `onnxruntime_perf_test -h` lists its options.

```bash
onnxruntime_perf_test -I -m times -r 50 -x 2 -p profile mobilenetv2_100_Opset17.onnx   # time of each node
```

**Not run on the board yet.** In QEMU on the computer the benchmark ran all four models (2026-12-23); that says
nothing about the times on the board.

## Limits

- CPU only. ONNX Runtime has no execution provider for Axera's NPU.
- The input is made by the benchmark, not a picture.
