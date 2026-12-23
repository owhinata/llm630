# Model conversion

This page explains how to convert PyTorch models (YOLO26 and YOLO11) and ONNX models into `.axmodel` files for the NPU. For ONNX models, see [Convert an ONNX model (for ONNX Runtime)](#convert-an-onnx-model-for-onnx-runtime). The conversion uses Pulsar2, Axera's compiler. The export and the conversion run in Docker containers, so you do not need to install PyTorch or Pulsar2 on the computer. `models/build.sh` uses Docker, `curl` and `sha256sum` on the computer.

```mermaid
flowchart LR
  PT["PyTorch model<br>(.pt)"] --> EX["export_yolo.py<br>exports to ONNX"]
  EX --> P2["Pulsar2<br>quantizes to 8 bits and compiles for the NPU"]
  IMG["Calibration images<br>(64 from COCO128, or your own images)"] --> P2
  P2 --> AX["models/out/NAME.axmodel<br>NAME.axmodel.names"]
  AX --> APP["camera_detect, webrtc_detect<br>(-DMODEL=...)"]
```

## Convert

The following example converts the pretrained YOLO26n that Ultralytics publishes, at 480 × 480. Run `fetch` only once, the first time.

```bash
models/build.sh fetch     # once: compiler (1.1 GB), YOLO26n, YOLO11n, calibration images, container for the export
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel
```

To convert a YOLO26 or YOLO11 model that you trained, pass the model file and the input size. The following example converts `my.pt` at 320 × 320.

```bash
models/build.sh yolo my.pt 320    # models/out/my-320-npu2.axmodel
```

In our measurement, one conversion took about 1 minute. The conversion has two stages. Both stages run in a container with networking disabled.

1. `export_yolo.py` exports the PyTorch model (`.pt`) to ONNX. The ONNX model does not include the post-processing that decodes the bounding boxes. This container has PyTorch, Ultralytics and OpenCV installed.
2. Pulsar2 quantizes the model to 8 bits and compiles it for the NPU. Calibration (the step that determines the value ranges for quantization) uses calibration images.

The conversion also writes `.axmodel.names`, a file with the class names, to the same directory as the converted model. The apps read the class names from this file.

### Arguments and environment variables

```
models/build.sh yolo [MODEL.pt] [SIZE] [NPU1|NPU2]
```

| Argument or variable | Default | Meaning |
|---|---|---|
| MODEL | The official YOLO26n | A YOLO26 or YOLO11 object detection model |
| SIZE | 640 | Input size: the number of pixels on one side. A multiple of 32 |
| `NPU2` / `NPU1` | `NPU2` | Use the whole NPU (`NPU2`) or half of it (`NPU1`). The apps in this repository use `NPU2` |
| `IMAGES=IMAGES.zip` | 64 images from COCO128 | Calibration images |
| `CALIBRATION=KL` etc. | `MinMax` | [Calibration method](#calibration-methods). `KL`, `MSE` and `Percentile` are also available |

## Use in the apps

To use the converted model, pass it to the app's `cmake` with `-DMODEL`. `MODEL` is a CMake cache variable. The following command also changes the model of an existing build directory. [Build and run an app](app_basics.md) explains `-DMODEL`.

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26n-480-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

`camera_detect` and `webrtc_detect` accept any YOLO26 or YOLO11 object detection model, whatever the number and the names of its classes.

## Convert an ONNX model (for ONNX Runtime)

`models/build.sh onnx` compiles an ONNX model that takes one image as its input with Pulsar2, and writes the following two files. Run `models/build.sh fetch` beforehand.

- `models/out/MODEL-npu2.axmodel`: the model compiled for the NPU
- `models/out/MODEL-npu2.onnx`: an ONNX file whose `EPContext` node refers to the `.axmodel` file above. ONNX Runtime runs this file on the NPU with the execution provider of [onnxruntime_benchmark](onnxruntime_benchmark.md). Place the `.axmodel` file in the same directory as this file.

The input of the compiled model is uint8, height × width × 3, RGB. The options specify the normalization and the colour order that the original model expects.

The script converts models whose input has one of the two forms in the following table. In both forms, the batch size is 1 (a dynamic batch size is fixed to 1). For a model with a dynamic input height and width, specify the input size with `--size`. A model with any other input causes an error.

| Input of the original model | Range that runs on the NPU | How to specify it |
|---|---|---|
| float, 1 × 3 × height × width (NCHW). The image normalized with `--mean` and `--std` | The whole model | Do not specify `--start` and `--end` |
| uint8, 1 × height × width × 3 (NHWC). The image before normalization | The range from `--start` to `--end` | Specify `--start` and `--end` |

```
models/build.sh onnx MODEL.onnx [NPU1|NPU2] [OPTION...]
```

| Option or variable | Default | Meaning |
|---|---|---|
| `NPU2` / `NPU1` | `NPU2` | Use the whole NPU (`NPU2`) or half of it (`NPU1`) |
| `--format RGB` / `--format BGR` | `RGB` | Colour order that the original model expects |
| `--mean R G B` | `0 0 0` | Mean that the original model expects (subtracted from the pixel values, 0 to 255) |
| `--std R G B` | `255 255 255` | Standard deviation that the original model expects (divides the result of the subtraction) |
| `--start TENSOR` | None | Runs only the range from this tensor to `--end` on the NPU. Specify it together with `--end` |
| `--end TENSOR...` | None | Keeps the part after these tensors as the part that runs on the CPU |
| `--size HEIGHT WIDTH` | None | Input size. Specify it when the input height and width of the original model are dynamic. A value that differs from the fixed input size of a model causes an error |
| `IMAGES=IMAGES.zip` | 64 images from COCO128 | Calibration images |
| `CALIBRATION=KL` etc. | `MinMax` | [Calibration method](#calibration-methods) |

The following three examples show a model that needs only the normalization, a model that expects BGR, and a detection model with a specified range.

```bash
# float, 1 × 3 × 224 × 224, (image - mean) / std: the whole model runs on the NPU
models/build.sh onnx mobilenetv2_100_Opset17.onnx --mean 123.675 116.28 103.53 --std 58.395 57.12 57.375
# a model that expects BGR and subtracts only the mean (a model from Caffe)
models/build.sh onnx inception-v1-12.onnx --format BGR --mean 123 117 104 --std 1 1 1
# a detection model that takes the image itself: only the network between two tensors runs on the NPU
models/build.sh onnx ssd_mobilenet_v1_12.onnx --mean 127.5 127.5 127.5 --std 127.5 127.5 127.5 \
    --size 300 300 --start Preprocessor/sub:0 --end concat:0 concat_1:0
```

With `--start` and `--end`, the part after `--end` stays unchanged in the ONNX file that the script writes, and runs on the CPU. The part before `--start` (the processing that normalizes the image) is removed from the ONNX file, and the compiled model does the same processing. The script verifies the following three points.

- The part before `--start` matches what `--mean`, `--std` and `--format` specify
- The output of the part kept for the CPU matches the output of the original model
- Among the tensors that the part kept for the CPU refers to, those that lose their producer after the split (tensors of the part before `--start`, and tensors inside the part that runs on the NPU) have values that do not depend on the values of the image. The script checks only these tensors. The tensors specified with `--end` are passed from the execution provider to the part kept for the CPU at every inference, so they may depend on the values of the image. The script decides this by following the dependencies in the graph ([changing](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L443-L485)). A value that does not depend on them (for example, a value determined only by the shape of the input) stays in the ONNX file as a constant. A value that may depend on them does not become a constant, and the script exits with an error

### Rewrites that the script applies

Before compiling, [`convert_onnx.py`](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py) rewrites the following three parts of the model into forms that give the same result.

| Target | Rewrite | Reason |
|---|---|---|
| `LRN` | Decomposes it into `Mul`, `Conv`, two `Sqrt`, `Mul` and `Div`, and quantizes this range to 16 bits. Supports only `beta` 0.75 | Pulsar2 does not support `LRN`. In our measurement, Inception v1 gave wrong results when this range was quantized to 8 bits |
| `AveragePool` that excludes its padding from the average | Replaces it with an `AveragePool` that includes the padding and a `Mul` with a constant, or with `GlobalAveragePool`. A node that uses `dilations`, `ceil_mode` or `auto_pad` is not rewritten | Pulsar2 compiles the original form of `AveragePool` for the CPU |
| The first `Conv` (with `--format BGR`) | Reverses the channel order of its weights, so that the model takes RGB | Pulsar2 does not change the colour order of the compiled model |

`models/build.sh test` verifies these rewrites and the split with `--start` and `--end`, using small models that the test ([test_convert_onnx.py](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/test_convert_onnx.py)) generates. Run `models/build.sh fetch` first: the test runs in the container that `fetch` builds. It uses neither Pulsar2 nor the board.

### Convert the models of onnxruntime_benchmark

`models/build.sh benchmark` converts the 6 models that [onnxruntime_benchmark](onnxruntime_benchmark.md#models) uses. It downloads 5 float ONNX models (259 MB in total) and Coral's face detection model (TensorFlow Lite), converts the face detection model to ONNX with `tflite`, and then converts the 6 models with `onnx`, each with its own options.

```bash
models/build.sh benchmark
```

### Convert TensorFlow Lite to ONNX

`models/build.sh tflite` converts a TensorFlow Lite model to a float ONNX model with [tf2onnx](https://github.com/onnx/tensorflow-onnx). A model quantized to 8 bits also becomes a float ONNX model. The first run builds a container with TensorFlow (1.7 GB).

```bash
models/build.sh tflite [MODEL.tflite]    # models/out/MODEL.onnx
```

Without a model, it downloads and converts Coral's face detection model (`ssd_mobilenet_v2_face_quant_postprocess.tflite`). The post-processing of a detection model becomes ONNX's `NonMaxSuppression`. This is not exactly the same as the post-processing of TensorFlow Lite. Whether the converted model detects the same faces as the original model is unverified.

## Measurement results

### YOLO26

Measured on 2026-12-20 on the board running the 6.18 kernel, with the first 500 images of COCO val2017.

| Model | Detection time | mAP50-95 (%) | mAP50-95 (%) before quantization (floating point) |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |

- The detection time is the sum of the NPU inference time and the post-processing time on the CPU (decoding the bounding boxes).
- Quantization lowered the mAP50-95 by 2 to 3 points.
- The mAP50-95 values in this table were measured before the apps began to remove [duplicate detections](../technical/yolo26_double_boxes.md) (two bounding boxes for the same object). With this removal, the mAP50-95 of `yolo26s-640-npu2` was 46.9 (2026-12-22).
- `yolo26s.pt` is published in the [same place](https://github.com/ultralytics/assets/releases/tag/v8.4.0) as `yolo26n.pt`. `fetch` does not download `yolo26s.pt`.

### Calibration methods

Pulsar2 uses the calibration images to determine the value range for quantization of each tensor. The environment variable `CALIBRATION` selects the calibration method (how Pulsar2 determines these ranges).

| Value | How the range is determined |
|---|---|
| `MinMax` (default) | Uses the range from the minimum to the maximum of the observed values |
| `Percentile` | Excludes rare outliers from the range |
| `MSE` | Uses the range that minimizes the mean squared error caused by quantization |
| `KL` | Uses the range that minimizes the difference between the value distributions before and after quantization (KL divergence) |

On 2026-12-21, we measured and compared the mAP50-95 on the board. The evaluation uses 500 images per model: COCO images for the official models, and images of heads for the [head detection models](head_detector.md).

| Model | mAP50-95 (%) with MinMax | mAP50-95 (%) with KL |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| Head detection model (YOLO26n, 480 × 480) | 42.3 | **43.8** |
| Head detection model (YOLO26s, 480 × 480) | 40.3 | **43.7** |
| Head detection model (YOLO26s, 640 × 640) | 41.8 | **44.6** |

Bold marks the higher mAP50-95 of the two methods. KL raised the mAP50-95 of the head detection models and lowered the mAP50-95 of the COCO models with 80 classes. For this reason, the default is MinMax. The calibration method does not change the detection time. For a model that you trained, convert it with both methods and compare the accuracy.

### YOLO11n

Measured on 2026-12-20 with the official model.

| Model | NPU inference time | mAP50 (%) | mAP50 (%) before quantization (floating point) |
|---|---|---|---|
| Model included in the stock system, 320 × 320 | 1.53 ms | 50.3 | 51.7 |
| `yolo11n-320-npu2` | 1.56 ms | 51.6 | 51.7 |
| `yolo11n-640-npu2` | 7.06 ms | 61.2 | 65.2 |

The NPU inference time is the time to run the model on the NPU. It does not include the post-processing time on the CPU.

The mAP50 values were measured with the 64 images of COCO128 that the calibration did not use. These images are few, and YOLO11n was trained with them, so treat the values as reference values for comparison within this table.

The YOLO26 table shows the mAP50-95 on 500 images of COCO val2017, and this table shows the mAP50 on 64 images of COCO128. The data and the metric differ, so the values of the two tables cannot be compared with each other.

## Notes and limitations

- `NPU1` uses half of the NPU. For YOLO11n converted with `NPU1`, the NPU inference time was 2.48 ms (320 × 320) and 11.7 ms (640 × 640).
- YOLO26 has two detection heads. The conversion uses the head that outputs one bounding box per object (the one-to-one head). However, this head also sometimes outputs two boxes for the same object. `camera_detect` and `webrtc_detect` remove the box with the lower confidence score when two boxes of the same class overlap (IoU) by more than 0.6. Do the same when you decode the output of a converted model in your own program.
- `models/build.sh onnx` converts an ONNX model whose input has one of the two forms in the table in [Convert an ONNX model (for ONNX Runtime)](#convert-an-onnx-model-for-onnx-runtime). The script generates the Pulsar2 configuration. Other kinds of models need their own export code and Pulsar2 configuration. Pulsar2 itself can convert any ONNX model that consists only of operators that the NPU supports. For the AX630C, specify `--target_hardware AX620E`.
- In our measurement on 2026-12-23, Pulsar2 loaded the calibration images only for a model with an input of 1 × 3 × height × width (NCHW). For a model with an input of 1 × height × width × 3 (NHWC), it could not load them.
- Pulsar2 must run as root in its container. As any other user, Pulsar2 cannot find its licence (`H0007`).
- YOLO26, YOLO11 and their weights are licensed under AGPL-3.0.
