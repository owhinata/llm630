#!/usr/bin/env python3
"""Writes a YOLO11 detection model as ONNX, and pictures for its quantization.

usage: export_yolo11.py MODEL.pt SIZE IMAGES.zip OUT_DIR

Makes OUT_DIR/model.onnx and OUT_DIR/calibration.tar. The model ends before the
boxes are decoded, as camera_detect needs it: its outputs have 64 numbers for
the box and one score for each class, per cell.
"""
import io
import sys
import tarfile
import types
import zipfile

import cv2
import numpy as np
import onnx
import onnxslim
import torch
from ultralytics import YOLO

PICTURES = 64
GRAY = 114
OUTPUTS = ["stride8", "stride16", "stride32"]


def heads(self, x):
    return [torch.cat((box(v), score(v)), 1).permute(0, 2, 3, 1)
            for box, score, v in zip(self.cv2, self.cv3, x)]


def letterbox(image, size):
    """Shrinks a picture to a square without changing its proportions."""
    h, w = image.shape[:2]
    scale = size / max(h, w)
    w, h = round(w * scale), round(h * scale)
    left, top = (size - w) // 2, (size - h) // 2
    out = np.full((size, size, 3), GRAY, np.uint8)
    out[top:top + h, left:left + w] = cv2.resize(
        image, (w, h), interpolation=cv2.INTER_AREA)
    return out


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    weights, size, images, out = sys.argv[1], int(sys.argv[2]), *sys.argv[3:]
    if size % 32:
        sys.exit("SIZE must be a multiple of 32")

    model = YOLO(weights).model.float().eval().fuse()
    detect = model.model[-1]
    if type(detect).__name__ != "Detect" or len(detect.cv2) != 3:
        sys.exit(f"{weights} is not a YOLO11 detection model")
    detect.forward = types.MethodType(heads, detect)
    path = f"{out}/model.onnx"
    torch.onnx.export(model, torch.zeros(1, 3, size, size), path,
                      input_names=["images"], output_names=OUTPUTS,
                      opset_version=17, dynamo=False)
    onnx.save(onnxslim.slim(onnx.load(path)), path)

    with zipfile.ZipFile(images) as source, \
            tarfile.open(f"{out}/calibration.tar", "w") as tar:
        names = sorted(n for n in source.namelist()
                       if n.lower().endswith((".jpg", ".jpeg", ".png")))
        for i, name in enumerate(names[:PICTURES]):
            image = cv2.imdecode(np.frombuffer(source.read(name), np.uint8),
                                 cv2.IMREAD_COLOR)
            data = cv2.imencode(".png", letterbox(image, size))[1].tobytes()
            info = tarfile.TarInfo(f"{i:03}.png")
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))


if __name__ == "__main__":
    main()
