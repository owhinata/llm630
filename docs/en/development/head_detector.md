# Head detector

The official YOLO models do not know the "head" of a person. This page trains a model that finds only heads and converts it for the NPU. [webrtc_detect](webrtc_detect.md#faces-over-heads) uses this model to put cartoon faces over heads.

```mermaid
flowchart LR
  F["fetch_heads.py<br>Pictures of heads from Open Images V7<br>49,308 pictures, about 18 GB"] --> T["train_heads.sh<br>Training on a computer with a GPU"]
  T --> PT["yolo26s-head.pt<br>heads.zip"]
  PT --> B["models/build.sh yolo<br>CALIBRATION=KL"]
  B --> W["webrtc_detect<br>Cartoon faces over heads"]
```

## Train

Training runs on a computer with a GPU. Copy `models/train/` to that computer and install PyTorch for the GPU, then run the following.

```bash
pip install -r requirements.txt
python fetch_heads.py heads                          # once, about 18 GB
./train_heads.sh heads out yolo26s.pt 640            # out/yolo26s-head.pt, out/heads.zip
```

It can be interrupted. The same command continues where it stopped.

Training time and results (Ryzen AI Max+ 395, ROCm):

| Model | Training | mAP50-95 on the validation pictures |
|---|---|---|
| YOLO26n, 480x480 | 30 epochs | 46.8 (46.9 even with 60 epochs) |
| YOLO26s, 640x640 | 30 epochs, about 9 hours (about 18 minutes per epoch) | 49.3 (reached after 15 epochs, then stayed there) |

## Convert

Copy the two files to `models/dl/` on the computer that converts, and convert.

```bash
CALIBRATION=KL IMAGES=models/dl/heads.zip models/build.sh yolo models/dl/yolo26s-head.pt 640
```

- For `IMAGES`, give the pictures of heads (`heads.zip`).
- For head detectors, `CALIBRATION=KL` loses less accuracy ([Ranges of the 8-bit numbers](model_conversion.md#ranges-of-the-8-bit-numbers)).

## Results

Tested on 2026-12-21 on the board. The test uses 500 pictures chosen from the test pictures of Open Images.

| Model | Detection | mAP50-95 | Before the conversion |
|---|---|---|---|
| Head detector (YOLO26n), 480, `CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| Head detector (YOLO26s), 480, `CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| Head detector (YOLO26s), 640, `CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

With cartoon faces over the camera's video (1280x720) in webrtc_detect, the times were as follows. All kept 29.3 pictures per second without skipping one. Drawing takes 1 to 4 ms.

| Model | Detection |
|---|---|
| Head detector (YOLO26s), 640 | 20.6 ms |
| Head detector (YOLO26s), 480 | 11.5 ms |
| Head detector (YOLO26n), 480 | 5.3 ms |

## Use

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26s-head-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

When it gets a model whose only class is `head`, webrtc_detect puts cartoon faces over the heads automatically.

!!! warning "This does not make people anonymous reliably"
    A head that the model misses is visible.

## Tried without effect

To raise the 8-bit accuracy of the YOLO26s head detector (640), we tried the following two ways. Neither was better than KL alone (44.6).

- **Training with simulated 8-bit numbers** (quantization-aware training, 2 epochs, 1.5 hours): The value with MinMax rose from 41.8 to 44.5, but that is about the same as the 44.6 of KL alone. KL after this training gave 41.2.
- **Pulsar2's `--quant.enable_adaround`**: It runs on the CPU, one picture at a time, so it would have taken about 90 hours. We did not run it.

MSE gave 42.6 and Percentile 40.2.
