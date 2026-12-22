# Train and convert a head detection model

The official YOLO models (the 80 classes of COCO) have no class for human heads. This page explains how to train a model that detects only heads and how to convert it for the NPU. [webrtc_detect](webrtc_detect.md#overlay-cartoon-faces-on-heads) overlays cartoon faces on the heads that this model detects.

```mermaid
flowchart LR
  F["fetch_heads.py<br>Images of heads from Open Images V7<br>49,308 images, about 18 GB"] --> T["train_heads.sh<br>Training on a computer with a GPU"]
  T --> PT["yolo26s-head.pt<br>heads.zip"]
  PT --> B["models/build.sh yolo<br>CALIBRATION=KL"]
  B --> W["webrtc_detect<br>Cartoon faces over heads"]
```

## Train

Training runs on a computer with a GPU. Copy `models/train/` of the repository to that computer, and install the PyTorch and torchvision builds for your GPU. Then run the following commands in the copied directory.

```bash
cd models/train                                      # the directory copied to the computer with the GPU
pip install -r requirements.txt
python fetch_heads.py heads                          # once, about 18 GB
./train_heads.sh heads out yolo26s.pt 640            # out/yolo26s-head.pt, out/heads.zip
```

If training is interrupted, run the same command again to resume it. When training finishes, `out/` contains two files. `yolo26s-head.pt` is the trained model, and `heads.zip` contains the calibration images.

The training time and the accuracy of the trained models were as follows (Ryzen AI Max+ 395, ROCm).

| Model | Training | mAP50-95 (%) on the validation images |
|---|---|---|
| YOLO26n, 480 × 480 | 30 epochs | 46.8 (46.9 with 60 epochs) |
| YOLO26s, 640 × 640 | 30 epochs, about 9 hours (about 18 minutes per epoch) | 49.3 (reached after 15 epochs, then almost constant) |

## Convert

Copy the two files that the training produced to `models/dl/` on the computer that runs the conversion. On that computer, run `models/build.sh fetch` beforehand ([Model conversion](model_conversion.md#convert)). Then convert the model with the following command.

```bash
CALIBRATION=KL IMAGES=models/dl/heads.zip models/build.sh yolo models/dl/yolo26s-head.pt 640
```

- For `IMAGES`, specify the images of heads (`heads.zip`) as the calibration images.
- For head detection models, quantization lost less accuracy with `CALIBRATION=KL` ([Calibration methods](model_conversion.md#calibration-methods)).

The converted model is `models/out/yolo26s-head-640-npu2.axmodel`.

## Measurement results

Measured on 2026-12-21 on the board. The evaluation used 500 images selected from the test images of Open Images.

| Model | Detection time | mAP50-95 (%) | mAP50-95 (%) before quantization (floating point) |
|---|---|---|---|
| Head detection model (YOLO26n, 480 × 480), `CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| Head detection model (YOLO26s, 480 × 480), `CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| Head detection model (YOLO26s, 640 × 640), `CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

The detection time is the sum of the NPU inference time and the post-processing time on the CPU (decoding the bounding boxes).

The mAP50-95 values in this table were measured before the apps began to remove [duplicate detections](../technical/yolo26_double_boxes.md) (two bounding boxes for the same object). With this removal, the mAP50-95 was 44.5 for the head detection model (YOLO26s, 640 × 640) (2026-12-22).

With cartoon faces over the camera video (1280 × 720) in webrtc_detect, the times were as follows. The times in this table are detection times including pre-processing. They include resizing with the TDP, NPU inference, post-processing on the CPU, and tracking. Every model ran at 29.3 fps with no dropped frames. Drawing took 1 to 4 ms per frame.

| Model | Detection time including pre-processing |
|---|---|
| Head detection model (YOLO26s, 640 × 640) | 20.6 ms |
| Head detection model (YOLO26s, 480 × 480) | 11.5 ms |
| Head detection model (YOLO26n, 480 × 480) | 5.3 ms |

## Use with webrtc_detect

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26s-head-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

When the specified model has `head` as its only class, webrtc_detect automatically overlays cartoon faces on the detected heads.

!!! warning "This feature does not guarantee anonymization"
    A face can remain visible when the model misses a head or tracking fails.

## Attempts to improve the accuracy after quantization

We looked for ways to raise the mAP50-95 after quantization of the YOLO26s head detection model (640 × 640). Among the methods that we measured, KL alone gave the highest mAP50-95 (44.6). AdaRound was not measured.

MinMax, KL, MSE and Percentile are calibration methods of Pulsar2. Quantization-aware training (QAT) trains the model while simulating 8-bit quantization.

| Method | mAP50-95 (%) | Result |
|---|---|---|
| MinMax | 41.8 | Baseline |
| KL | 44.6 | Highest |
| Quantization-aware training (QAT, 2 epochs, 1.5 hours) + MinMax | 44.5 | About the same as KL alone |
| Quantization-aware training (QAT) + KL | 41.2 | Lower (below the baseline) |
| MSE | 42.6 | Lower than KL |
| Percentile | 40.2 | Lower than KL |
| Pulsar2's AdaRound (`--quant.enable_adaround`) | Not measured | It processes one image at a time on the CPU. We stopped it after the start, because its speed indicated about 90 hours to finish |
