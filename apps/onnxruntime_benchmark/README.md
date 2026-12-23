# onnxruntime_benchmark

Measures how long models take on the NPU, with [ONNX Runtime](https://onnxruntime.ai/)'s own benchmark,
`onnxruntime_perf_test`. Library and benchmark are in the [root file system](../../rootfs/README.md). This
directory has what ONNX Runtime lacks, an execution provider for Axera's NPU, and a script that runs all
models.

## How a model gets to the NPU

The NPU runs only models that Axera's compiler Pulsar2 has compiled on a PC (`.axmodel`), so the execution
provider compiles nothing on the board. [`models/build.sh`](../../models/README.md#onnx-models-for-onnx-runtime)
makes two files of an ONNX model:

- `NAME-npu2.axmodel`: the model, or the part of it that the NPU can run, compiled
- `NAME-npu2.onnx`: what ONNX Runtime loads. In the place of the compiled part it has one node, `EPContext`,
  that names the `.axmodel` file next to it. This is ONNX Runtime's own way for models that were compiled
  before.

The execution provider (`libaxera_ep.so`, in [`src/`](src/)) takes these nodes and runs them with Axera's SDK
(`AX_ENGINE`). The other nodes run on the CPU, with ONNX Runtime's own provider. It takes only the nodes that
`models/build.sh` made for it (`source` is `AxeraExecutionProvider`).

## Models

Those of coral-dev's `litert-benchmark`. The compiled models take a picture as a camera gives it: 8 bits,
height × width × 3, red first. What the model expects instead (float, another order, mean and scale) is part of
the compiled model.

| Model | File | From | Picture | On the NPU |
|---|---|---|---|---|
| Inception v1 | `inception-v1-12` | [ONNX Model Zoo](https://huggingface.co/onnxmodelzoo) | 224 × 224 | all |
| Inception v4 | `inception_v4_Opset17` | ONNX Model Zoo | 299 × 299 | all |
| MobileNet v1 1.0 | `mobilenet_v1_1.0_224` | [MLCommons](https://github.com/mlcommons/inference/blob/master/vision/classification_and_detection/README.md) (Zenodo) | 224 × 224 | all |
| MobileNet v2 1.0 | `mobilenetv2_100_Opset17` | ONNX Model Zoo | 224 × 224 | all |
| SSD MobileNet v1 (COCO) | `ssd_mobilenet_v1_12` | ONNX Model Zoo | 300 × 300 | the network; the detections are made on the CPU |
| SSD MobileNet v2 (faces) | `ssd_mobilenet_v2_face_quant_postprocess` | [Coral](https://github.com/google-coral/test_data), converted | 320 × 320 | the network; the detections are made on the CPU |

Except for the last, they are not the files of coral-dev: those are TensorFlow Lite models with other weights;
only the architectures are the same. The zoo has no MobileNet v1 and no face detector. The face detector exists
only as coral-dev's file, with 8-bit numbers; `models/build.sh` writes it as float ONNX first.

Of the two detectors, the part that makes detections of the network's boxes and scores (with loops and
`NonMaxSuppression`) cannot be compiled for the NPU. It stays in `NAME-npu2.onnx` and runs on the CPU, so their
times include it.

## Build and run

[Build and run an app](../../README.md#build-and-run-an-app) explains the commands. The models are made on the
PC first, with Docker; that downloads 265 MB and then takes about 7 minutes (longer the first time, when it
builds a container with TensorFlow).

```bash
models/build.sh fetch           # once: the compiler and the pictures for the quantization
models/build.sh benchmark       # models/out/NAME-npu2.onnx and .axmodel, six models
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/onnxruntime_benchmark -B build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target run   # copy to the board, run all models
llm630 ctest --test-dir build/onnxruntime_benchmark             # -LE board: only the tests on the PC
```

The build needs ONNX Runtime's headers, which `rootfs/build.sh` puts in `build/onnxruntime`, and the board
needs the root file system that it makes.

On the board, in `/home/debian/work/onnxruntime_benchmark`:

```bash
./onnxruntime_benchmark.sh                                     # all models, 10 runs
./onnxruntime_benchmark.sh --runs 50 mobilenetv2_100_Opset17-npu2.onnx
```

It prints one line per model: the time to make the session, the first run and the average of the runs after it,
in ms. When the benchmark does not give all three, the line says `NO RESULT` and the script fails.

The script runs on the NPU only models with a node `EPContext` for the execution provider, and stops before
it measures anything when a model is not one. The execution provider takes no other node, so a model as it is
before the compilation would run on the CPU alone, also with the execution provider. `--device cpu` refuses
every model with a node `EPContext`, which the CPU cannot run. [`epcontext.py`](src/epcontext.py) reads this
from the nodes of the graph, by the rule of the execution provider: the operator `EPContext` of the domain
`com.microsoft`, for the NPU with the attribute `source` `AxeraExecutionProvider`. The same words elsewhere
in the file, in a description for example, do not count. It needs Python, which the root file system has, and
no package.

For everything else run the benchmark itself; `onnxruntime_perf_test -h` lists its options. The benchmark
itself does not check the model: with a model that is not compiled it measures the CPU.

```bash
onnxruntime_perf_test -I -m times -r 50 --plugin_ep_libs "axera|$PWD/libaxera_ep.so" \
    --plugin_eps AxeraExecutionProvider mobilenetv2_100_Opset17-npu2.onnx
```

### On the CPU

To compare, the models as they are before the compilation run on the CPU. `-DCPU=ON` copies them to the board,
too (280 MB):

```bash
llm630 cmake -DCPU=ON build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target deploy
./onnxruntime_benchmark.sh --device cpu --threads 2             # on the board
```

MobileNet v2 took 156 ms on average that way (2026-12-23, 2 threads, 10 runs), and 1.15 ms on the NPU.

## Tested

On the board, 2026-12-23, Linux 6.18.70, 50 runs, the input made by the benchmark:

| Model | Session (ms) | Average (ms) |
|---|---|---|
| Inception v1 | 182 | 5.64 |
| Inception v4 | 1015 | 15.57 |
| MobileNet v1 1.0 | 125 | 1.16 |
| MobileNet v2 1.0 | 108 | 1.14 |
| SSD MobileNet v1 (COCO) | 6392 | 79.7 |
| SSD MobileNet v2 (faces) | 179 | 4.07 |

- Of the detectors' times the node on the NPU took about 3.0 ms and 2.3 ms (ONNX Runtime's profile, `-p`). The
  rest is the part on the CPU: SSD MobileNet v1 makes its detections with a loop over the 90 classes.
- With pictures that the quantization had not used, the four classifiers gave on the board exactly what they
  give in Pulsar2's simulator, and the class of the model before for 8 to 10 of 10 pictures (3 of 4 for
  Inception v4). The detectors found 13 of the 15 objects and 2 of the 2 faces that the models before found.
- `ctest` passes its seven tests, two on the board (`deploy`, `mobilenetv2`) and five on the PC.
- On the board the script refuses models that are not for the device, as on the PC. `epcontext.py` takes
  0.12 to 0.17 s for a model there (0.17 s for the 170 MB of Inception v4 before the compilation).
- A session that is made while the board sets its clock (the first minute after a start, when it has a
  network) gets a wrong time in the first column.

On the PC, in QEMU, with stand-ins for Axera's libraries ([`test/`](test/)): ONNX Runtime loads the execution
provider, gives it the node `EPContext` of a test model, and the results are the ones of the stand-in (`ep`,
`benchmark`). A model that is not compiled runs there on the CPU (`cpu`), and the script refuses it for the NPU
(`not_compiled`). `script` checks, with a stand-in for the benchmark, what the script does with models that are
not for the device (also one that only has the words in its description, and one compiled for another
execution provider) and with results that are not complete. That is what `ctest -LE board` runs.

## Limits

- The input is made by the benchmark, not a picture.
- The execution provider copies each input and output between ONNX Runtime's memory and the NPU's.
- One picture at a time, and only models that `models/build.sh onnx` has made.
