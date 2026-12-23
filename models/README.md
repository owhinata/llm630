# Models for the NPU

Makes `.axmodel` files with Axera's compiler Pulsar2. Both steps run in Docker containers; the computer needs
Docker, curl and sha256sum.

```bash
models/build.sh fetch     # once: compiler (1.1 GB), YOLO26n, YOLO11n, pictures, container for the first step
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel
```

For your own training result, YOLO26 or YOLO11, give its file and the size:

```bash
models/build.sh yolo my.pt 320    # models/out/my-320-npu2.axmodel
```

A conversion takes about a minute. It has two steps, each in its own container without network:

1. `export_yolo.py` writes the PyTorch model (`.pt`) as ONNX, without the part that decodes the boxes.
   The container has PyTorch, Ultralytics and OpenCV.
2. Pulsar2 turns the numbers into 8 bits and compiles the model for the NPU. To choose the ranges of the numbers
   it needs example pictures: 64 from COCO128, or your own with `IMAGES=pictures.zip`.

[webrtc_detect](../apps/webrtc_detect/README.md) and [camera_detect](../apps/camera_detect/README.md) use the result.
Next to it is a file `.axmodel.names` with the names of the classes, which both read.

## ONNX from TensorFlow Lite

```bash
models/build.sh tflite [MODEL.tflite]    # models/out/MODEL.onnx
```

Writes a TensorFlow Lite model as ONNX with [tf2onnx](https://github.com/onnx/tensorflow-onnx), in a container
with TensorFlow (1.7 GB, built the first time). 8-bit numbers become float. Without a file it converts Coral's
face detector, `ssd_mobilenet_v2_face_quant_postprocess.tflite`, which it downloads; that is for
[onnxruntime_benchmark](../apps/onnxruntime_benchmark/README.md). This step does not make an axmodel.

## Train a head detector

The official models do not know heads. [`train/`](train/) trains one for the cartoon faces of
[webrtc_detect](../apps/webrtc_detect/README.md#faces-over-heads), on a computer with a GPU: 49,308 pictures from
Open Images V7 with the class "Human head". Copy the directory there and install PyTorch for the GPU, then:

```bash
pip install -r requirements.txt
python fetch_heads.py heads                          # once, about 18 GB
./train_heads.sh heads out yolo26s.pt 640            # out/yolo26s-head.pt, out/heads.zip
```

It can be interrupted; the same command continues. Copy both files to `models/dl/` on this computer and convert:

```bash
CALIBRATION=KL IMAGES=models/dl/heads.zip models/build.sh yolo models/dl/yolo26s-head.pt 640
```

`CALIBRATION=KL` loses less for heads (see [Ranges of the 8-bit numbers](#ranges-of-the-8-bit-numbers)).

On a Ryzen AI Max+ 395 (ROCm), one of the 30 epochs takes about 18 minutes with YOLO26s at 640x640. For YOLO26n at
480x480, 60 epochs were no better than 30 (mAP50-95 46.9 and 46.8 on the validation pictures). YOLO26s at 640x640
reached 49.3 after 15 epochs and stayed there (9 hours for 30 epochs).

## Results

### YOLO26

**Tested 2026-12-20** on the board with the 6.18 kernel, with the first 500 pictures of COCO val2017:

| Model | Detection | mAP50-95 | Before the conversion |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |
| Our own head detector (YOLO26n), 480, `CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| Our own head detector (YOLO26s), 480, `CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| Our own head detector (YOLO26s), 640, `CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

Detection includes the decoding of the boxes on the CPU. The head detectors (tested 2026-12-21) have one class and
their own 500 pictures from the test pictures of Open Images;
`IMAGES` had pictures of heads. `yolo26s.pt` is in the
[same place](https://github.com/ultralytics/assets/releases/tag/v8.4.0) as `yolo26n.pt`; `fetch` does not download it.

With the camera at 1280x720 and the cartoon faces (webrtc_detect), detection took 20.6 ms with the YOLO26s head
detector at 640, 11.5 ms at 480 and 5.3 ms with YOLO26n at 480; drawing 1 to 4 ms. All kept 29.3 pictures per
second without skipping one.

### Ranges of the 8-bit numbers

**Tested 2026-12-21.** Pulsar2 chooses the range of every tensor from the example pictures. `CALIBRATION` chooses
how: MinMax takes everything that occurs, Percentile leaves out the rarest values, MSE makes the error smallest and
KL keeps the shape of the distribution. mAP50-95 on the board, with the same 500 pictures as above (COCO for the
official models, heads for the head detectors):

| Model | MinMax | KL |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| Head detector, YOLO26n, 480 | 42.3 | **43.8** |
| Head detector, YOLO26s, 480 | 40.3 | **43.7** |
| Head detector, YOLO26s, 640 | 41.8 | **44.6** |

KL helps the head detectors and hurts the 80 classes of COCO, so the default stays MinMax. With the YOLO26s head
detector, MSE gave 42.6 and Percentile 40.2. The speed is the same.

Training with simulated 8-bit numbers (quantization-aware training, 2 epochs, 1.5 hours) did not help it: it
raised MinMax from 41.8 to 44.5, no better than KL alone, and KL after it gave 41.2. Pulsar2's
`--quant.enable_adaround` was stopped soon after its start: it works on the CPU, one picture at a time, and
would have taken about 90 hours.

### YOLO11n

**Tested 2026-12-20** with the official model:

| Model | NPU time | mAP50 | Before the conversion |
|---|---|---|---|
| Already on the board, 320x320 | 1.53 ms | 50.3 | 51.7 |
| `yolo11n-320-npu2` | 1.56 ms | 51.6 | 51.7 |
| `yolo11n-640-npu2` | 7.06 ms | 61.2 | 65.2 |

The mAP is from the 64 pictures of COCO128 that the conversion does not use. They are few, and YOLO11n was trained
with them, so use the numbers only to compare. In camera_detect, detection takes 3.1 ms with 320 and 12.9 ms with
640. With scaling that is 35 ms per picture, so 640 is slightly too slow for 30 pictures per second.

## Notes

- `NPU2` uses the whole NPU, as the programs here do. `NPU1` uses half of it and took 2.48 and 11.7 ms.
- The apps accept YOLO26 and YOLO11 detection models with any classes. Of the two heads of YOLO26, the conversion
  takes the one that gives one box per object.
- Other kinds of models need their own export and configuration. Pulsar2 itself accepts any ONNX model whose
  operators the NPU supports; use `--target_hardware AX620E` for the AX630C.
- Pulsar2 must run as root in its container. Otherwise it does not find its licence (`H0007`).
- YOLO26, YOLO11 and their weights have the AGPL-3.0 licence.
