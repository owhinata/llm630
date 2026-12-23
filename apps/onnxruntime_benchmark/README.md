# onnxruntime_benchmark

Measures how long models take on the CPU, with [ONNX Runtime](https://onnxruntime.ai/)'s own benchmark,
`onnxruntime_perf_test`. Library and benchmark are in the [root file system](../../rootfs/README.md); this
directory has the models and a script that runs them all.

The models are those of coral-dev's `litert-benchmark`, as float ONNX: what a conversion to axmodel would start
from. This app does not make or run axmodels.

| Model | File | From | Input |
|---|---|---|---|
| Inception v1 | `inception-v1-12` | [ONNX Model Zoo](https://huggingface.co/onnxmodelzoo) | 1 × 3 × 224 × 224, float |
| Inception v4 | `inception_v4_Opset17` | ONNX Model Zoo | 1 × 3 × 299 × 299, float |
| MobileNet v1 1.0 | `mobilenet_v1_1.0_224` | [MLCommons](https://github.com/mlcommons/inference/blob/master/vision/classification_and_detection/README.md) (Zenodo) | 1 × 3 × 224 × 224, float |
| MobileNet v2 1.0 | `mobilenetv2_100_Opset17` | ONNX Model Zoo | 1 × 3 × 224 × 224, float |
| SSD MobileNet v1 (COCO) | `ssd_mobilenet_v1_12` | ONNX Model Zoo | 1 × 300 × 300 × 3, 8 bits (the model takes any size and scales it to this one) |
| SSD MobileNet v2 (faces) | `ssd_mobilenet_v2_face_quant_postprocess` | [Coral](https://github.com/google-coral/test_data), converted | 1 × 320 × 320 × 3, 8 bits |

Except for the last, they are not the files of coral-dev: those are TensorFlow Lite models with 8-bit numbers and
other weights; only the architectures are the same. The zoo has no MobileNet v1 and no face detector.

The face detector exists only as coral-dev's file. [`models/build.sh tflite`](../../models/README.md#onnx-from-tensorflow-lite)
writes it as ONNX: the weights are its 8-bit numbers as float, and the part after the network uses ONNX's
`NonMaxSuppression`, which is not exactly what TensorFlow Lite does. Whether it finds the same faces was not tested.

## Build and run

[Build and run an app](../../README.md#build-and-run-an-app) explains the commands. The first `cmake`
downloads five models (259 MB). The face detector is added when `models/build.sh tflite` has made it; that needs
Docker and builds a container with TensorFlow (1.7 GB) the first time.

```bash
models/build.sh tflite          # once, for the face detector; without it the app has five models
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

**Not run on the board yet.** In QEMU on the computer the benchmark ran all six models (2026-12-23); that says
nothing about the times on the board.

## Limits

- CPU only. ONNX Runtime has no execution provider for Axera's NPU.
- The input is made by the benchmark, not a picture.
