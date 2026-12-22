# Model conversion

This page converts a PyTorch model into an `.axmodel` file for the NPU. It uses Axera's compiler Pulsar2. The computer needs only Docker.

```mermaid
flowchart LR
  PT["PyTorch model<br>(.pt)"] --> EX["export_yolo.py<br>writes it as ONNX"]
  EX --> P2["Pulsar2<br>turns it into 8 bits and compiles it for the NPU"]
  IMG["Example pictures<br>(64 from COCO128, or your own pictures)"] --> P2
  P2 --> AX["models/out/NAME.axmodel<br>NAME.axmodel.names"]
  AX --> APP["camera_detect, webrtc_detect<br>(-DMODEL=...)"]
```

## Convert

```bash
models/build.sh fetch     # once: compiler (1.1 GB), YOLO26n, YOLO11n, pictures, container for the export
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel
models/build.sh yolo my.pt 320    # your own training result, YOLO26 or YOLO11, 320x320
```

One conversion takes about 1 minute. It has two steps, and each runs in a container without network.

1. `export_yolo.py` writes the PyTorch model (`.pt`) as ONNX. It leaves out the part that decodes the boxes. The container has PyTorch, Ultralytics and OpenCV.
2. Pulsar2 turns the numbers into 8 bits and compiles the model for the NPU. To choose the ranges of the numbers, it uses example pictures.

Next to the result, the conversion makes a file `.axmodel.names` with the names of the classes. The apps read it too.

### Arguments and environment variables

```
models/build.sh yolo [MODEL.pt] [SIZE] [NPU1|NPU2]
```

| | Default | Meaning |
|---|---|---|
| MODEL | The official YOLO26n | A detection model, YOLO26 or YOLO11 |
| SIZE | 640 | Number of pixels of one side of the input |
| `NPU2` / `NPU1` | `NPU2` | Use the whole NPU or half of it. The apps of this repository use `NPU2` |
| `IMAGES=PICTURES.zip` | 64 pictures from COCO128 | Example pictures to choose the ranges |
| `CALIBRATION=KL` etc. | `MinMax` | How the ranges are chosen. `KL`, `MSE`, `Percentile` |

## Use in the apps

Add `-DMODEL` to the first `cmake`.

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26n-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

The apps accept YOLO26 and YOLO11 detection models with any classes.

## Results

### YOLO26

Tested on 2026-12-20 on the board with the 6.18 kernel, with the first 500 pictures of COCO val2017.

| Model | Detection | mAP50-95 | Before the conversion |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |

- "Detection" includes the time to decode the boxes on the CPU.
- The conversion lowers the mAP by 2 to 3.
- `yolo26s.pt` is in the [same place](https://github.com/ultralytics/assets/releases/tag/v8.4.0) as `yolo26n.pt`. `fetch` does not download it.

### Ranges of the 8-bit numbers

Pulsar2 chooses the range of the 8-bit numbers of every tensor from the example pictures. `CALIBRATION` chooses how.

| Value | How the range is chosen |
|---|---|
| `MinMax` (default) | Takes everything that occurs |
| `Percentile` | Leaves out the rarest values |
| `MSE` | Makes the error smallest |
| `KL` | Keeps the shape of the distribution |

On 2026-12-21, we compared the mAP50-95 on the board. Each test uses 500 pictures: COCO for the official models, pictures of heads for the head detectors.

| Model | MinMax | KL |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| Head detector, YOLO26n, 480 | 42.3 | **43.8** |
| Head detector, YOLO26s, 480 | 40.3 | **43.7** |
| Head detector, YOLO26s, 640 | 41.8 | **44.6** |

KL helps the head detectors and hurts the 80 classes of COCO. So the default stays MinMax. The speed is the same. For your own model, try both and compare.

### YOLO11n

Tested on 2026-12-20 with the official model.

| Model | NPU time | mAP50 | Before the conversion |
|---|---|---|---|
| Already on the board, 320x320 | 1.53 ms | 0.503 | 0.517 |
| `yolo11n-320-npu2` | 1.56 ms | 0.516 | 0.517 |
| `yolo11n-640-npu2` | 7.06 ms | 0.612 | 0.652 |

The mAP is from the 64 pictures of COCO128 that the conversion does not use. They are few, and YOLO11n was trained with them, so use the numbers only to compare.

## Notes

- `NPU1` uses half of the NPU. With YOLO11n it took 2.48 ms (320) and 11.7 ms (640).
- YOLO26 has two heads. The conversion takes the one that gives one box per object. But this head also sometimes gives two boxes for the same object. `camera_detect` and `webrtc_detect` remove the box with the lower score when two boxes of the same class overlap (IoU) by more than 0.6. Do the same when you read the boxes from a converted model in your own program.
- Other kinds of models need their own export and configuration. Pulsar2 itself accepts any ONNX model whose operators the NPU supports. Use `--target_hardware AX620E` for the AX630C.
- Pulsar2 must run as root in its container. Otherwise it does not find its licence (`H0007`).
- YOLO26, YOLO11 and their weights have the AGPL-3.0 licence.
