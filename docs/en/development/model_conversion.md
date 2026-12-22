# Model conversion

This page explains how to convert a PyTorch model into an `.axmodel` file for the NPU. The conversion uses Pulsar2, Axera's compiler. The export and the conversion run in Docker containers, so you do not need to install PyTorch or Pulsar2 on the computer. `models/build.sh` uses Docker, `curl` and `sha256sum` on the computer.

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
- Models other than YOLO26 and YOLO11 object detection models need their own export code and Pulsar2 configuration. Pulsar2 itself can convert any ONNX model that consists only of operators that the NPU supports. For the AX630C, specify `--target_hardware AX620E`.
- Pulsar2 must run as root in its container. As any other user, Pulsar2 cannot find its licence (`H0007`).
- YOLO26, YOLO11 and their weights are licensed under AGPL-3.0.
