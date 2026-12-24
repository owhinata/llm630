# camera_detect

This app detects objects in the camera (SC850SL) video on the NPU and shows the video and the bounding boxes in a browser. It is implemented with Axera's SDK only, without GStreamer. It is a good way to check that the camera, the ISP, the NPU and the encoder work.

```mermaid
flowchart LR
  CAM["Camera<br>SC850SL"] --> ISP["ISP<br>3840 × 2160"]
  ISP --> VPP["VPP<br>scales to 1280 × 720"]
  VPP --> TDP["TDP<br>scales to 320 × 180 (RGB)"]
  TDP --> PAD["Padding<br>70 pixels top and bottom<br>320 × 320"]
  PAD --> NPU["NPU<br>YOLO inference"]
  NPU --> DEC["CPU<br>decodes bounding boxes<br>(post-processing)"]
  VPP --> ENC["H.264 encoder<br>1280 × 720, 4 Mbit/s"]
  ENC --> WEB["Browser"]
  DEC -- "detections (JSON)" --> WEB
```

The sizes in the diagram are for the default model (the YOLO11n that the stock system includes, with a 320 × 320 input).

The model input is square. The app scales the 1280 × 720 frame down to 320 × 180, keeping the aspect ratio, and writes it into the middle of the model input (320 × 320). The 70 pixels that remain at the top and at the bottom are padding. For a 640 × 640 model, it scales the frame down to 640 × 360, and 140 pixels at the top and at the bottom are padding.

The video and the detections are sent to the browser separately. The browser draws the boxes over the video.

## Performance

Measured on 2026-12-20, on Linux 6.18, with the YOLO11n (320 × 320 input) that the stock system includes.

| Processing | Processing unit | Time per frame |
|---|---|---|
| Colour correction, exposure control, white balance (3840 × 2160) | ISP | not measured |
| Scale down to 1280 × 720, then to 320 × 180 (RGB), and write into the model input | VPP, TDP | 21.9 ms |
| Detection (NPU inference + post-processing on the CPU) | NPU, CPU | 3.1 ms |
| H.264 encoding for the browser (1280 × 720, 4 Mbit/s) | H.264 encoder | not measured (runs in parallel with detection) |

The 3.1 ms is the detection time: the sum of the NPU inference time and the post-processing time on the CPU (decoding the bounding boxes).

- The frame rate was 30 fps (frames per second) while the app streamed H.264 video to a browser. There were no dropped frames in 62 seconds.
- Without streaming, the app used about 15 to 20 % of the two CPUs.

On Linux 7.3.10, the three tests of the app on the board passed on 2026-12-24, but the processing times, the frame rate and the CPU usage in this section have not been measured again.

## Build and run

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

`run` transfers the app to `/home/debian/work/camera_detect`. If there is no model there, it copies the model that the stock system includes. Then it runs the app.

While the app runs, open <http://127.0.0.1:8080/> in a browser on the computer. Press Ctrl-C to stop the app. Tested with Chrome and Firefox. The video appears 0.1 to 0.2 seconds after the browser receives it.

[Build and run an app](app_basics.md) explains the commands.

### Run directly on the board

```bash
cd /home/debian/work/camera_detect
./camera_detect --port 8080 yolo11n.axmodel
```

By default, the app listens only on `127.0.0.1`. Therefore, only the board itself can open the page. To open it from the computer, run `adb forward tcp:8080 tcp:8080` on the computer to forward the board's port to the computer.

The app listens on the IPv4 address given with `--address`. With the default, a computer on the same network cannot open the page by the board's name, at <http://llm630.local:8080/> (for the name, see [Connecting to the board](../setup/connections.md#ssh); for the warning, see [Options](#options)). In the test of 2026-12-24 (Linux 7.3.10, Wi-Fi, a Linux computer), the app was started with `--address 0.0.0.0`, which listens on all IPv4 addresses, and `curl` on the computer fetched the page from `http://llm630.local:8080/`. With the default, the connection was refused. A single address of the board with `--address`, and viewing the video in a browser that opened the page by the name, have not been verified.

## Options

Run the app without arguments to print all options.

| Option | Meaning |
|---|---|
| `--port N` | Serve the video at `http://127.0.0.1:N/` |
| `--address A` | IPv4 address to listen on (default `127.0.0.1`). Lets other computers view the video, too, at this address of the board (`0.0.0.0` means all IPv4 addresses) |
| `--frames N` | Exit after processing N frames |
| `--threshold T` | Confidence threshold, greater than 0 and less than 1 (default 0.45) |
| `--save FILE` | Save the last frame as a JPEG with the bounding boxes drawn |
| `--tuning FILE` | ISP settings file for this camera |

!!! warning "`--address 0.0.0.0` has no password"
    **Anyone** on the network can view the camera video.

## Output

The app prints one line per frame. The line has the frame number and, for each detected object, the name, the confidence score and the box coordinates `[left top right bottom]`. The coordinates are positions in pixels in the 4K (3840 × 2160) frame.

```
486  person 0.58 [1537 17 2511 682]
```

## Change the model

With the default model, the video covers only a 320 × 180 area of the 320 × 320 input. The app may therefore fail to detect small or distant objects. A 640 × 640 model detects them more easily. In the measurement on 2026-12-20, on Linux 6.18, with YOLO11n at 640 × 640, however, the detection time was 12.9 ms and the processing time per frame, together with scaling, was 35 ms. This exceeds the 33.3 ms that 30 fps requires.

The following example converts YOLO11n at 640 × 640 and uses it in camera_detect. Run `models/build.sh fetch` only once, the first time.

```bash
models/build.sh fetch                            # once
models/build.sh yolo models/dl/yolo11n.pt 640    # models/out/yolo11n-640-npu2.axmodel

llm630 cmake -S apps/camera_detect -B build/camera_detect -DMODEL=models/out/yolo11n-640-npu2.axmodel
llm630 cmake --build build/camera_detect --target run
```

YOLO26 models work, too. [Model conversion](model_conversion.md) explains how to convert a model.

## Notes and limitations

- In a dark room, auto exposure lengthens the exposure time, so the frame rate drops. At night, it has dropped to 11 to 25 fps.
- Only one program can use the camera and the NPU at a time.
