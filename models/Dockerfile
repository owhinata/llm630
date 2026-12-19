# PyTorch, Ultralytics and OpenCV, to write YOLO models as ONNX. See build.sh.
FROM python:3.12-slim
RUN pip install --no-cache-dir --extra-index-url https://download.pytorch.org/whl/cpu \
        torch==2.16.0+cpu torchvision==0.29.2+cpu ultralytics==8.4.250 \
        onnx==1.24.0 onnxslim==0.1.101 onnxruntime==1.32.0 \
 && pip uninstall -y opencv-python \
 && pip install --no-cache-dir opencv-python-headless==5.1.0.95
ENV HOME=/tmp YOLO_OFFLINE=true
WORKDIR /data
