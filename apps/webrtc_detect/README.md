# webrtc_detect

Finds objects in the picture of the SC850SL camera with YOLO26 or YOLO11 on the NPU, draws them into the picture and
shows the video in web browsers with WebRTC. Built from [our GStreamer elements](../../rootfs/gst_axera/README.md).

**Tested 2026-12-20** with YOLO26n at 480x480 and Chrome: 29 to 30 pictures per second in 1280x720 and 1920x1080.
Two browsers at once took about 80 % of one CPU.

| Step | Done by | Time per picture |
|---|---|---|
| Picture, 3840x2160 | ISP (`axcamerasrc`) | |
| Shrink to 1280x720 | VPP, in a thread of its own | 20 ms |
| Shrink to the model's input, detection | TDP, NPU; the CPU decodes the boxes | 7.6 ms |
| Boxes and names | CPU (OpenCV) | about 1 ms |
| H.264 | H.264 encoder (`axh264enc`) | in parallel |
| Sending, for each browser | CPU (`rtph264pay`, `webrtcbin`) | |

In 1280x720, detection takes 14 ms with YOLO26s at 480x480 and 25 ms at 640x640, both with 28 to 30 pictures per
second. [models/](../../models/README.md) compares how well they detect.

The pictures stay in the hardware's memory, without copies. Without a browser, nothing is drawn or encoded.

## Build and run

Make the model first ([models/](../../models/README.md)). Without it, the stock system's YOLO11n is used.

```bash
models/build.sh fetch                            # once
models/build.sh yolo models/dl/yolo26n.pt 480

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

Open <http://127.0.0.1:8080/> on the computer while it runs; Ctrl-C ends it.
[Build and run an app](../../README.md#build-and-run-an-app) explains the commands. For your own model, add
`-DMODEL=models/out/NAME.axmodel` to the first `cmake`. On the board, `./webrtc_detect` without arguments
shows all options, such as `--size 1920x1080`.

## Faces over heads

With a model that finds only heads (its one class is called `head`), the app puts a cartoon face over each head
instead of a box, like `head_faces` of our Coral board:

```bash
llm630 cmake -DMODEL=models/out/yolo26s-head-640-npu2.axmodel -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

A tracker follows the heads, so each track keeps its face, and a head stays covered for 5 pictures after it was last
detected. Drawing took 4.4 ms per picture in our test. `--boxes` draws boxes instead; `--faces` puts faces over the
objects of any model, but many large ones take too long for 30 pictures per second.

**This does not make people anonymous reliably:** a head that the model misses is visible.

## Network

**The page comes through USB, but the video does not:** it goes by UDP from the board's network address to the
browser. So the board and the computer must be in the same network, such as the same Wi-Fi.

Only who can open the page gets the video, and that is at first only a computer on USB. `--address 0.0.0.0` lets
**everyone** in the network watch, without a password. At most 4 browsers can watch at once. The page is at the
address given with `--address`; with the default, `127.0.0.1`, another computer cannot open it by the board's
name, <http://llm630.local:8080/> ([Name](../../rootfs/README.md)). The test of 2026-12-24 used `0.0.0.0`, all
IPv4 addresses; one address of the board alone was not tested.

Bad Wi-Fi makes the video stop for moments. Packets are spread over time and lost ones are sent again, but
when the connection is gone for a second, the video continues only with the next key picture. `--bitrate 2000` may help.

## Connection

The browser sends its offer with `POST /whep` and gets the answer as the reply, as in WHEP. There are no STUN or
TURN servers, so it does not work across the internet.
