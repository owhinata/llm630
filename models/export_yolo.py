#!/usr/bin/env python3
"""Writes a YOLO11 or YOLO26 detection model as ONNX, and pictures for its quantization.

usage: export_yolo.py MODEL.pt SIZE IMAGES.zip OUT_DIR

Makes OUT_DIR/model.onnx, model.names and calibration.tar. The model ends before the
boxes are decoded, as camera_detect needs it. Per cell, the outputs of YOLO11 have
64 numbers for the box and one score for each class. Those of YOLO26 have the 4
distances to the sides of the box, and in other outputs the scores: their ranges
differ much, and each output gets 8 bits for its range.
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
STRIDES = [8, 16, 32]


def yolo11_heads(self, x):
    return [torch.cat((box(v), score(v)), 1).permute(0, 2, 3, 1)
            for box, score, v in zip(self.cv2, self.cv3, x)]


def yolo26_heads(self, x):
    return [layer(v).permute(0, 2, 3, 1)
            for box, score, v in zip(self.one2one_cv2, self.one2one_cv3, x)
            for layer in (box, score)]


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

    model = YOLO(weights).model.float().eval()
    detect = model.model[-1]
    with open(f"{out}/model.names", "w") as names:
        names.writelines(f"{model.names[i]}\n" for i in range(detect.nc))
    if type(detect).__name__ != "Detect" or len(detect.cv2) != 3 \
            or detect.reg_max not in (1, 16):
        sys.exit(f"{weights} is not a YOLO11 or YOLO26 detection model")
    yolo26 = detect.reg_max == 1
    if yolo26:
        # Of its two heads, fuse() keeps the one that gives one box per object.
        detect.end2end = True
        outputs = [f"{kind}{s}" for s in STRIDES for kind in ("box", "score")]
    else:
        outputs = [f"stride{s}" for s in STRIDES]
    model = model.fuse()
    detect.forward = types.MethodType(
        yolo26_heads if yolo26 else yolo11_heads, detect)
    path = f"{out}/model.onnx"
    torch.onnx.export(model, torch.zeros(1, 3, size, size), path,
                      input_names=["images"], output_names=outputs,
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
