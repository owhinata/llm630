# Models for the NPU

Makes `.axmodel` files with Axera's compiler Pulsar2. Only Docker is needed.

```bash
models/build.sh fetch     # once: compiler (1.1 GB), YOLO11n, pictures, container for the first step
models/build.sh yolo11    # models/out/yolo11n-640-npu2.axmodel
models/build.sh yolo11 my.pt 320    # your own training result, 320x320
```

A conversion takes about a minute. It has two steps, each in its own container without network:

1. `export_yolo11.py` writes the PyTorch model (`.pt`) as ONNX, without the part that decodes the boxes.
   The container has PyTorch, Ultralytics and OpenCV.
2. Pulsar2 turns the numbers into 8 bits and compiles the model for the NPU. To choose the ranges of the numbers
   it needs example pictures: 64 from COCO128, or your own with `IMAGES=pictures.zip`.

Copy the result to the board and give it to [camera_detect](../apps/camera_detect/README.md).

## Results

**Tested 2026-12-20** with the official YOLO11n, on the board with the 6.18 kernel:

| Model | NPU time | mAP50 | Before the conversion |
|---|---|---|---|
| Already on the board, 320x320 | 1.53 ms | 0.503 | 0.517 |
| `yolo11n-320-npu2` | 1.56 ms | 0.516 | 0.517 |
| `yolo11n-640-npu2` | 7.06 ms | 0.612 | 0.652 |

The mAP is from the 64 pictures of COCO128 that the conversion does not use. They are few, and YOLO11n was trained
with them, so use the numbers only to compare. In camera_detect, detection takes 3.1 ms with 320 and 12.9 ms with
640. With scaling that is 35 ms per picture, so 640 is slightly too slow for 30 pictures per second.

## Notes

- `NPU2` uses the whole NPU, as the programs here do. `NPU1` uses half of it and took 2.48 and 11.7 ms.
- camera_detect accepts only YOLO11 detection models with the 80 classes of COCO.
- Other kinds of models need their own export and configuration. Pulsar2 itself accepts any ONNX model whose
  operators the NPU supports; use `--target_hardware AX620E` for the AX630C.
- Pulsar2 must run as root in its container. Otherwise it does not find its licence (`H0007`).
- YOLO11 and its weights have the AGPL-3.0 licence.
