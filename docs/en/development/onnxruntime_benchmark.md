# onnxruntime_benchmark

This app measures the inference time of models converted for the NPU with `onnxruntime_perf_test`, the benchmark tool of [ONNX Runtime](https://onnxruntime.ai/). ONNX Runtime and `onnxruntime_perf_test` are part of the [root file system](../technical/rootfs.md#onnx-runtime). The app consists of an execution provider (EP) that lets ONNX Runtime use Axera's NPU, and a script that runs the models one after another.

```mermaid
flowchart LR
  subgraph PC["PC"]
    SRC["ONNX model"] --> CONV["models/build.sh onnx<br>compiles with Pulsar2"]
    CONV --> WRAP["NAME-npu2.onnx<br>EPContext node and the part for the CPU"]
    CONV --> AX["NAME-npu2.axmodel<br>the part compiled for the NPU"]
  end
  subgraph BOARD["Board"]
    PERF["onnxruntime_perf_test<br>ONNX Runtime"] --> EP["libaxera_ep.so<br>runs the EPContext node"]
    PERF --> CPU["CPU EP<br>runs the other nodes"]
    EP --> NPU["NPU<br>AX_ENGINE"]
  end
  WRAP --> PERF
  AX --> EP
```

The NPU runs only models that Pulsar2, Axera's compiler, has compiled on the PC (`.axmodel`). The EP therefore compiles nothing on the board. [`models/build.sh onnx`](model_conversion.md#convert-an-onnx-model-for-onnx-runtime) generates the following two files from an ONNX model.

- `NAME-npu2.axmodel`: the compiled model, or the compiled part of it that the NPU can run
- `NAME-npu2.onnx`: the file that ONNX Runtime loads. One `EPContext` node replaces the compiled part. `EPContext` is ONNX Runtime's standard node for a precompiled model, and it refers to the `.axmodel` file in the same directory by its file name.

The EP (`libaxera_ep.so`) runs the `EPContext` node with the inference engine of Axera's SDK (`AX_ENGINE`). ONNX Runtime's CPU EP runs the other nodes.

## Models

The app uses six models. The input of every compiled model is one image: uint8, height × width × 3, RGB. The preprocessing that the original model expects (conversion to float, colour order, normalization with a mean and a standard deviation) is part of the compiled model.

| Model | File name | Source | Input size | Range that runs on the NPU |
|---|---|---|---|---|
| Inception v1 | `inception-v1-12` | [ONNX Model Zoo](https://huggingface.co/onnxmodelzoo) | 224 × 224 | The whole model |
| Inception v4 | `inception_v4_Opset17` | ONNX Model Zoo | 299 × 299 | The whole model |
| MobileNet v1 1.0 | `mobilenet_v1_1.0_224` | [MLCommons](https://github.com/mlcommons/inference/blob/master/vision/classification_and_detection/README.md) (Zenodo) | 224 × 224 | The whole model |
| MobileNet v2 1.0 | `mobilenetv2_100_Opset17` | ONNX Model Zoo | 224 × 224 | The whole model |
| SSD MobileNet v1 (COCO) | `ssd_mobilenet_v1_12` | ONNX Model Zoo | 300 × 300 | The convolutional network. The post-processing that produces the detections runs on the CPU |
| SSD MobileNet v2 (face detection) | `ssd_mobilenet_v2_face_quant_postprocess` | [Coral](https://github.com/google-coral/test_data) (converted from TensorFlow Lite) | 320 × 320 | The convolutional network. The post-processing that produces the detections runs on the CPU |

- In the two detection models, the post-processing that produces the detections from the bounding boxes and confidence scores of the convolutional network (loops and `NonMaxSuppression`) cannot be compiled for the NPU. This part stays in `NAME-npu2.onnx` and runs on the CPU. The inference times of these two models therefore include the post-processing on the CPU.
- The face detection model is published as a TensorFlow Lite model quantized to 8 bits. `models/build.sh` converts it to a float ONNX model before compiling it.

## Performance

Measured on 2026-12-23 on the board (Linux 6.18.70) with two runs of `./onnxruntime_benchmark.sh --runs 50`. `onnxruntime_perf_test` generated the input. The values are the averages of the two runs.

| Model | Session creation time (ms) | Average inference time (ms) |
|---|---|---|
| Inception v1 | 182 | 5.64 |
| Inception v4 | 1015 | 15.57 |
| MobileNet v1 1.0 | 125 | 1.16 |
| MobileNet v2 1.0 | 108 | 1.14 |
| SSD MobileNet v1 (COCO) | 6392 | 79.7 |
| SSD MobileNet v2 (face detection) | 179 | 4.07 |

- The inference time is the time of one inference in ONNX Runtime. In addition to the NPU inference time, it includes the copies of the input and the output in the EP. For the two detection models, it also includes the post-processing on the CPU.
- The `EPContext` node of the detection models took about 3.0 ms for SSD MobileNet v1 and about 2.3 ms for SSD MobileNet v2 (face detection), according to the profile of `onnxruntime_perf_test` (`-p`). The rest is the post-processing on the CPU. The post-processing of SSD MobileNet v1 produces its detections with a loop over each of the 90 classes.

### Output verification

On 2026-12-23, we compared the outputs for images (COCO128) that were not used for the calibration.

- For the four classification models, the output on the board matched the output of Pulsar2's simulator (`pulsar2 run`) bit for bit.
- The following table compares the output with that of the model before quantization (ONNX Runtime on the CPU). Many images in COCO128 do not belong to any ImageNet class, so the top-1 class changes for images whose first and second scores are close.

| Model | Number of images | Cosine similarity of the output (average / minimum) | Images with the same top-1 class |
|---|---|---|---|
| Inception v1 | 10 | 0.9988 / 0.9945 | 10 |
| Inception v4 | 4 | 0.9931 / 0.9872 | 3 |
| MobileNet v1 1.0 | 10 | 0.9597 / 0.8719 | 8 |
| MobileNet v2 1.0 | 10 | 0.9921 / 0.9818 | 8 |

- For the two detection models, we compared the detections with a confidence score of 0.5 or higher with those of the model before quantization (10 images). Two detections count as the same when they have the same class and an IoU of 0.5 or higher. SSD MobileNet v1 found 13 detections where the model before quantization found 15, and all 13 matched a detection of that model (average IoU 0.966). SSD MobileNet v2 (face detection) found 2 where the model before quantization found 2, and both matched (average IoU 0.984).

## Build and run

Building and running the app requires the following two items.

- The headers of ONNX Runtime, which `rootfs/build.sh` generates in `build/onnxruntime`
- A board with the root file system that contains ONNX Runtime ([Getting started](../setup/getting_started.md))

Convert the models on the PC first. `models/build.sh benchmark` downloads 265 MB and converts the six models. In the measurement of 2026-12-23, it took about 7 minutes on a PC with 16 cores. The first run takes longer, because it builds a container with TensorFlow.

```bash
models/build.sh fetch           # only once: Pulsar2 and the calibration images
models/build.sh benchmark       # models/out/NAME-npu2.onnx and .axmodel (six models)
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/onnxruntime_benchmark -B build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target run
```

`run` transfers the EP, the scripts (`onnxruntime_benchmark.sh` and `epcontext.py`) and the models to `/home/debian/work/onnxruntime_benchmark` on the board, and runs the six models one after another. The script prints one line per model. The values are the session creation time, the time of the first inference and the average time of the inferences after it, in ms. When the script cannot get one of the three values from the output of `onnxruntime_perf_test`, it prints `NO RESULT` on that line and exits with a non-zero status.

### Run directly on the board

```bash
cd /home/debian/work/onnxruntime_benchmark
./onnxruntime_benchmark.sh                                             # all models, 10 runs
./onnxruntime_benchmark.sh --runs 50 mobilenetv2_100_Opset17-npu2.onnx
```

For options that the script does not have, run `onnxruntime_perf_test` directly. `onnxruntime_perf_test -h` lists its options. A direct run does not include the model check that the script does ([Notes and limitations](#notes-and-limitations)).

```bash
onnxruntime_perf_test -I -m times -r 50 --plugin_ep_libs "axera|$PWD/libaxera_ep.so" \
    --plugin_eps AxeraExecutionProvider mobilenetv2_100_Opset17-npu2.onnx
```

### Run on the CPU

For comparison, the models before the conversion can run on the CPU. With `-DCPU=ON`, the models before the conversion (280 MB) are also transferred to the board.

```bash
llm630 cmake -DCPU=ON build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target deploy
./onnxruntime_benchmark.sh --device cpu --threads 2             # run this on the board
```

On the CPU of the board, the average inference time of the MobileNet v2 model before the conversion was 156 ms (2026-12-23, 2 threads, average of 10 inferences, input generated by `onnxruntime_perf_test`). Under the same conditions, the model converted for the NPU took 1.15 ms.

### Tests

```bash
llm630 ctest --test-dir build/onnxruntime_benchmark             # with -LE board, only the tests on the PC
```

| Test | Where it runs | What it does |
|---|---|---|
| `deploy` | Board | Transfers the app to the board |
| `mobilenetv2` | Board | Runs MobileNet v2 on the NPU and verifies the format of the script's output |
| `ep` | PC (QEMU) | Verifies the results when ONNX Runtime loads the EP and runs the `EPContext` node of a test model |
| `benchmark` | PC (QEMU) | Verifies that the script can run `onnxruntime_perf_test` with the EP |
| `cpu` | PC (QEMU) | Verifies that a test model in the form before the conversion runs on the CPU alone |
| `not_compiled` | PC (QEMU) | Verifies that the script does not run a model in the form before the conversion with `--device npu`, and exits with an error |
| `script` | PC | Uses a stub of `onnxruntime_perf_test` to verify what the script does with models that do not match the device (including a model that has `EPContext` and the name of the EP only in its description, and a model converted for another EP) and with output that lacks a value |

The tests on the PC (QEMU) use stubs ([test/](https://github.com/owhinata/llm630/tree/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/test)) in place of Axera's libraries, so they do not need the NPU. On 2026-12-23, we confirmed that all seven tests (two on the board, five on the PC) pass.

## Options

The options of `onnxruntime_benchmark.sh` ([source](https://github.com/owhinata/llm630/blob/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/src/onnxruntime_benchmark.sh)):

| Option | Default | Meaning |
|---|---|---|
| `--device npu` / `--device cpu` | `npu` | `npu`: runs the models converted with `models/build.sh` (`NAME-npu2.onnx`) with the EP. `cpu`: runs the models before the conversion on the CPU. A model that does not match the device makes the script exit with an error before it measures anything |
| `--threads N` | 2 | Number of threads for the part that runs on the CPU |
| `--runs N` | 10 | Number of measured inferences. One inference that is not measured runs before them |
| `MODEL.onnx...` | All models for the specified device in the directory of the script | Models to run |

## EP implementation

The EP is a shared library that uses ONNX Runtime's API for plugin EPs. It does not link against the ONNX Runtime library. `onnxruntime_perf_test` loads it with `--plugin_ep_libs`.

| File | Contents |
|---|---|
| [factory.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/factory.cc) | The entry points that ONNX Runtime calls (`CreateEpFactories`, `ReleaseEpFactory`) and the EP factory |
| [ep.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/ep.cc) | Selection of the nodes to run (`GetCapability`), loading of the model (`Compile`) and inference (`Compute`) |
| [npu.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/npu.cc) | Calls to Axera's SDK (`AX_SYS`, `AX_ENGINE`) |

- `GetCapability` selects only the `EPContext` nodes whose `source` attribute is `AxeraExecutionProvider`. `models/build.sh onnx` sets this attribute.
- `Compile` loads the `.axmodel` file that the node refers to, and allocates a buffer of the memory that the NPU uses (CMM) for each input and output.
- `Compute` copies the input to its buffer, runs the inference with `AX_ENGINE_RunSync`, and copies the output to ONNX Runtime's tensor.
- The inputs and outputs of the node are mapped to those of the `.axmodel` by name. Those whose names do not match are mapped to one with the same type and size.

## Notes and limitations

- A relative path in `--plugin_ep_libs` is resolved from the directory of the `onnxruntime_perf_test` executable, not from the current directory. Specify the EP library with an absolute path. The script passes an absolute path.
- Right after the board boots, the session creation time can be invalid. `onnxruntime_perf_test` measures the session creation time with the system clock. A board connected to a network synchronizes its clock after boot, so a session created during that time gets an invalid creation time. The average inference time was not affected.
- When `NAME-npu2.onnx` runs without the EP, ONNX Runtime returns an error that no EP can run the `EPContext` node.
- The EP runs no node other than `EPContext` nodes. A model before the conversion therefore runs on the CPU alone, even with the EP. The script checks all models before it measures anything, and exits with an error when a model does not match the device. A direct run of `onnxruntime_perf_test` has no such check, so with a model before the conversion it measures the inference time on the CPU.
- [epcontext.py](https://github.com/owhinata/llm630/blob/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/src/epcontext.py) does the model check by reading the nodes of the model's graph. The same strings in other parts of the file (for example, in the model's description) do not affect the result. It uses only the Python standard library. On the board, the check took 0.12 to 0.17 s per model (2026-12-23; 0.17 s is for the 170 MB Inception v4 model before the conversion).

    | Device | Models that it accepts |
    |---|---|
    | `--device npu` | Models with a node whose operator is `EPContext`, whose domain is `com.microsoft` and whose `source` attribute is `AxeraExecutionProvider`. This is the condition by which the EP selects a node |
    | `--device cpu` | Models without an `EPContext` node of the domain `com.microsoft`, whatever the value of its `source` attribute |
- The input is data that `onnxruntime_perf_test` generates. It is not an image.
- For every inference, the EP copies the input and the output between ONNX Runtime's memory and the NPU's memory.
- One inference processes one image. Only models converted with `models/build.sh onnx` can run.

## Unverified items

- The inference time on the CPU (`--device cpu`) has not been measured for the five models other than MobileNet v2.
- For the classification models, the breakdown of the inference time into the NPU inference time and the time of the copies and other processing has not been measured.
- Whether the ONNX model converted from the TensorFlow Lite face detection model detects the same faces as the original model is unverified. The comparison was between the converted float ONNX model and the model converted from it for the NPU.
