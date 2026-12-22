# webrtc_detect

This app finds objects in the picture of the camera (SC850SL) with the NPU, draws boxes into the picture and shows the video in web browsers with WebRTC. It is built from [GStreamer elements](gstreamer.md) (`axcamerasrc`, `axh264enc`).

```mermaid
flowchart LR
  CAM["axcamerasrc<br>ISP, 3840x2160"] --> S["Shrink<br>VPP, 1280x720"]
  S --> D["Detection<br>shrink with TDP, NPU"]
  D --> DR["Drawing<br>CPU (OpenCV)"]
  DR --> E["axh264enc<br>H.264"]
  E --> T["tee"]
  T --> W1["rtph264pay, webrtcbin<br>Browser 1"]
  T --> W2["rtph264pay, webrtcbin<br>Browser 2"]
```

The pictures stay in the hardware's memory while they are processed, without copies. When no browser is connected, nothing is drawn or encoded.

## Performance

Tested on 2026-12-20 with YOLO26n (480x480) and Chrome. Both 1280x720 and 1920x1080 gave 29 to 30 pictures per second. Sending to two browsers at once took about 80 % of one CPU.

| Step | Done by | Time per picture |
|---|---|---|
| Picture (3840x2160) | ISP (`axcamerasrc`) | |
| Shrink to 1280x720 | VPP, in a thread of its own | 20 ms |
| Shrink to the model's input, detection | TDP, NPU. The CPU decodes the boxes | 7.6 ms |
| Drawing of boxes and names | CPU (OpenCV) | about 1 ms |
| H.264 | H.264 encoder (`axh264enc`) | runs in parallel |
| Sending (for each browser) | CPU (`rtph264pay`, `webrtcbin`) | |

In 1280x720, the time of the detection depends on the model. All of them kept 28 to 30 pictures per second.

| Model | Detection |
|---|---|
| YOLO26n 480x480 | 7.6 ms |
| YOLO26s 480x480 | 14 ms |
| YOLO26s 640x640 | 25 ms |

[Model conversion](model_conversion.md#results) shows how well each model detects.

## Build and run

Make the model first ([Model conversion](model_conversion.md)).

```bash
models/build.sh fetch                            # once
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

Open <http://127.0.0.1:8080/> on the computer while it runs. Ctrl-C ends it.

The first `cmake` decides which model is used.

| Case | Model used |
|---|---|
| With `-DMODEL=models/out/NAME.axmodel` | That model |
| Without it, and `models/out/yolo26n-480-npu2.axmodel` exists | That YOLO26n |
| Without it, and that file does not exist either | The stock system's YOLO11n |

## Network

!!! warning "The page comes through USB, but the video does not"
    The video goes by UDP from the board's network address to the browser. The board and the computer must be in the same network, such as the same Wi-Fi.

```mermaid
flowchart LR
  subgraph BOARD["Board"]
    APP["webrtc_detect"]
  end
  subgraph PCN["Computer"]
    BR["Browser"]
  end
  BR -- "Page and negotiation of the connection (HTTP)<br>USB: adb forward" --> APP
  APP -- "Video (UDP)<br>Network such as Wi-Fi" --> BR
```

- Only who can open the page gets the video. At first, that is only a computer on USB.
- `--address 0.0.0.0` lets **everyone** in the network watch, without a password.
- At most 4 browsers can watch at once.
- The app uses no STUN or TURN servers. The video cannot be watched across the internet.
- The browser sends its offer with `POST /whep` and gets the answer as the reply (the same form as WHEP).

Bad Wi-Fi makes the video stop for moments. Packets are spread over time and lost ones are sent again, but when the connection is gone for 1 second, the video continues only with the next key picture. `--bitrate 2000` may help. [Wi-Fi setup](../setup/wifi_sd.md#when-the-video-stops-with-a-weak-signal) explains what to do with a weak signal.

## Faces over heads

With a model that finds only heads (its one class is called `head`), the app puts a cartoon face over each head instead of a box.

```bash
llm630 cmake -DMODEL=models/out/yolo26n-head-480-npu2.axmodel -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

- A tracker follows the heads, so the same person keeps the same face.
- A head stays covered for 5 pictures after it was last detected.
- Drawing took 4.4 ms per picture in the test.
- `--boxes` draws boxes instead. `--faces` puts faces over the objects of any model, but many large faces take too long for 30 pictures per second.

[Head detector](head_detector.md) explains how to make the head detector.

!!! warning "This does not make people anonymous reliably"
    A head that the model misses is visible.

## Options

On the board, `./webrtc_detect` without arguments shows all options.

| Option | Meaning |
|---|---|
| `--port N` | Port of the page (default 8080) |
| `--address A` | Let other computers also open the page at this address of the board (`0.0.0.0`: all). There is no password |
| `--size WxH` | Size of the video. `1280x720` (default) or `1920x1080` |
| `--bitrate N` | Bitrate of the video, kbit/s (default 4000) |
| `--threshold T` | Lowest score, 0 to 1 (default 0.45, with faces 0.25) |
| `--faces` | Put a cartoon face over each object. The default with a model that finds only heads |
| `--boxes` | Draw boxes with names |
| `--frames N` | Stop after N pictures |
| `--print` | For each picture, print the name, the score and `[left top right bottom]` (as shares of the picture) of the objects |

To change the command that `run` runs, add `-DRUN_COMMAND` to `cmake`.

```bash
llm630 cmake -S apps/webrtc_detect -B build/webrtc_detect \
    -DRUN_COMMAND='./webrtc_detect --size 1920x1080 @MODEL@'
```
