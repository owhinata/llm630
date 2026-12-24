# webrtc_detect

This app detects objects in the camera (SC850SL) video on the NPU, draws the bounding boxes into the video and streams it to web browsers with WebRTC. Its pipeline is built from [GStreamer elements](gstreamer.md) (`axcamerasrc`, `axh264enc`).

```mermaid
flowchart LR
  CAM["axcamerasrc<br>ISP, 3840 × 2160"] --> S["Scaling<br>VPP, 1280 × 720"]
  S --> D["Detection<br>scaling with the TDP, inference on the NPU"]
  D --> DR["Drawing<br>CPU (OpenCV)"]
  DR --> E["axh264enc<br>H.264"]
  E --> T["tee"]
  T --> W1["rtph264pay, webrtcbin<br>Browser 1"]
  T --> W2["rtph264pay, webrtcbin<br>Browser 2"]
```

The frames stay in hardware memory while they are processed and are not copied. When no browser is connected, the app neither draws nor encodes.

## Performance

Measured on 2026-12-20 with Linux 6.18, YOLO26n (480 × 480 input) and Chrome. The frame rate was 29 to 30 fps (frames per second) at both 1280 × 720 and 1920 × 1080. Streaming to two browsers at once used about 80 % of one CPU. With Linux 7.3.10, the 3 tests on the board passed on 2026-12-24 ([Test results](../technical/kernel_7.3.md#test-results)), but the frame rate, the CPU usage and the processing times in this section were not measured again.

| Processing | Processing unit | Time per frame |
|---|---|---|
| Frame output (3840 × 2160) | ISP (`axcamerasrc`) | not measured |
| Scale down to 1280 × 720 | VPP, in a dedicated thread | 20 ms |
| Detection including preprocessing (scaling to the model input, NPU inference, post-processing on the CPU) | TDP, NPU, CPU | 7.6 ms |
| Drawing the bounding boxes and class names | CPU (OpenCV) | about 1 ms |
| H.264 encoding | H.264 encoder (`axh264enc`) | not measured (runs in parallel) |
| Sending (for each browser) | CPU (`rtph264pay`, `webrtcbin`) | not measured |

The 7.6 ms is the detection time including preprocessing: the sum of scaling with the TDP, NPU inference and post-processing on the CPU (decoding the bounding boxes). With cartoon faces ([Overlay cartoon faces on heads](#overlay-cartoon-faces-on-heads)), it also includes tracking (matching objects from frame to frame). The 5.7 ms in [Model conversion](model_conversion.md#measurement-results) covers only NPU inference and post-processing. The two values differ because they cover different ranges.

At 1280 × 720, the detection time including preprocessing depends on the model. All models kept 28 to 30 fps.

| Model | Detection time including preprocessing |
|---|---|
| YOLO26n 480 × 480 | 7.6 ms |
| YOLO26s 480 × 480 | 14 ms |
| YOLO26s 640 × 640 | 25 ms |

[Model conversion](model_conversion.md#measurement-results) shows the detection accuracy of each model.

## Build and run

Convert the model first ([Model conversion](model_conversion.md)).

```bash
models/build.sh fetch                            # once
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

While the app runs, open <http://127.0.0.1:8080/> in a browser on the computer. Press Ctrl-C to stop the app.

The first `cmake` run decides which model is used.

| Condition at the first `cmake` run | Model used |
|---|---|
| With `-DMODEL=models/out/NAME.axmodel` | The specified model |
| Without it, and `models/out/yolo26n-480-npu2.axmodel` exists | That YOLO26n |
| Without it, and that file does not exist either | The YOLO11n that the stock system includes |

`MODEL` is a CMake cache variable. To change the model later, run `cmake` again with `-DMODEL=...` ([Build and run an app](app_basics.md)).

## Network

!!! warning "The page arrives through USB, but the video does not go through USB"
    The video is sent by UDP from the board's network address to the browser. The board and the computer must be connected to the same network, such as the same Wi-Fi network.

```mermaid
flowchart LR
  subgraph BOARD["Board"]
    APP["webrtc_detect"]
  end
  subgraph PCN["Computer"]
    BR["Browser"]
  end
  BR -- "Page and signaling (HTTP)<br>USB: adb forward" --> APP
  APP -- "Video (UDP)<br>Network such as Wi-Fi" --> BR
```

- Only browsers that can open the page can receive the video. By default, only a computer connected by USB can open the page.
- With `--address 0.0.0.0`, **anyone** on the network can view the video without a password.
- By default, the app listens only on `127.0.0.1`. With the default, another computer cannot open the page at <http://llm630.local:8080/>, with the name of the board ([Connecting to the board](../setup/connections.md#ssh)). The app listens on the address given with `--address`. In the test of 2026-12-24 (Linux 7.3.10, Wi-Fi), the app was started with `--address 0.0.0.0`, which listens on all IPv4 addresses, and `curl` on a Linux computer fetched the page from `http://llm630.local:8080/`. With the default, the connection was refused. A single address of the board with `--address`, and viewing the video in a browser that opened the page by the name, have not been verified.
- At most 4 browsers can be connected at once.
- The app uses no STUN or TURN servers. The video cannot be viewed over the internet.
- For signaling (the exchange of connection parameters), the browser sends an SDP offer with `POST /whep` and receives the SDP answer in the response (the same format as WHEP).

A poor Wi-Fi connection makes the video stop for a moment. The app spreads the packets over time (pacing) and retransmits lost packets. Even so, when the connection is lost for 1 second, the video does not update until the next keyframe. Lowering the bitrate with `--bitrate 2000` may help. [Wi-Fi setup](../setup/wifi_sd.md#when-a-weak-signal-interrupts-the-video) explains what to do when the received signal strength is low.

## Overlay cartoon faces on heads

With a model that detects only heads (a model whose only class is `head`), the app draws a cartoon face over each head instead of a bounding box. The following example uses `models/out/yolo26s-head-640-npu2.axmodel`, which the steps in the [head detection model page](head_detector.md) produce.

```bash
llm630 cmake -DMODEL=models/out/yolo26s-head-640-npu2.axmodel -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

- The app tracks the detected heads from frame to frame. Heads with the same track ID get the same cartoon face. The app does not guarantee that it identifies the same person.
- When a head is no longer detected, the app keeps showing its cartoon face for 5 frames after the last detection.
- In the measurement, drawing took 4.4 ms per frame.
- `--boxes` draws bounding boxes instead of cartoon faces. `--faces` puts cartoon faces over the detected objects of any model. However, with many large cartoon faces, the app cannot keep 30 fps.

!!! warning "This feature does not guarantee anonymization"
    A face can appear in the video when the detection misses a head or the tracking fails.

## Options

On the board, run `./webrtc_detect` without arguments to print all options.

| Option | Meaning |
|---|---|
| `--port N` | Port number of the HTTP server that serves the page (default 8080) |
| `--address A` | Listen address (default `127.0.0.1`). Lets other computers open the page, too, at this address of the board (`0.0.0.0` means all IPv4 addresses). There is no password |
| `--size WxH` | Resolution of the video. `1280x720` (default) or `1920x1080` |
| `--bitrate N` | Bitrate of the video in kbit/s (default 4000) |
| `--threshold T` | Confidence threshold, 0 or greater and less than 1. If it is 0 or omitted, the default is used (normally 0.45, with cartoon faces 0.25) |
| `--faces` | Put a cartoon face over each detected object. The default with a model that detects only heads |
| `--boxes` | Draw bounding boxes with class names |
| `--frames N` | Exit after processing N frames |
| `--print` | For each frame, print the name, the confidence score and `[left top right bottom]` (coordinates normalized by the width and height of the frame) of the detected objects |

To change the command that `run` runs, add `-DRUN_COMMAND` to `cmake`. The following example changes the resolution of the video. To listen on all IPv4 addresses, specify `-DRUN_COMMAND='./webrtc_detect --address 0.0.0.0 @MODEL@'`.

```bash
llm630 cmake -S apps/webrtc_detect -B build/webrtc_detect \
    -DRUN_COMMAND='./webrtc_detect --size 1920x1080 @MODEL@'
```
