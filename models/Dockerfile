# PyTorch, Ultralytics and OpenCV, to write YOLO models as ONNX. See build.sh.
FROM python:3.12-slim
COPY requirements.txt /
RUN pip install --no-cache-dir -r /requirements.txt \
 && pip uninstall -y opencv-python \
 && pip install --no-cache-dir opencv-python-headless==5.1.0.95
ENV HOME=/tmp YOLO_OFFLINE=true
WORKDIR /data
