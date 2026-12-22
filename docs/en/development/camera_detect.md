# camera_detect

This app finds objects in the video of the camera (SC850SL) with the NPU and shows them in a browser. It uses only Axera's SDK, without GStreamer. It is a good way to check that the camera, the ISP, the NPU and the encoder work.

```mermaid
flowchart LR
  CAM["Camera<br>SC850SL"] --> ISP["ISP<br>3840x2160"]
  ISP --> VPP["VPP<br>shrinks to 1280x720"]
  VPP --> TDP["TDP<br>shrinks to the model's input (RGB)"]
  TDP --> NPU["NPU<br>YOLO"]
  NPU --> DEC["CPU<br>decodes the boxes"]
  VPP --> ENC["H.264 encoder<br>1280x720, 4 Mbit/s"]
  ENC --> WEB["Browser"]
  DEC -- "boxes (JSON)" --> WEB
```

The video and the boxes reach the browser separately, and the browser draws the boxes over the video.

## Performance

Tested 2026-12-20 with the YOLO11n (320x320) of the stock system.

| Step | Done by | Time per picture |
|---|---|---|
| Colours, exposure, white balance (3840x2160) | ISP | |
| Shrink to 1280x720, then to 320x180 (RGB) in the model's input | VPP, TDP | 21.9 ms |
| Detection | NPU. The CPU decodes the boxes | 3.1 ms |
| H.264 for the browser (1280x720, 4 Mbit/s) | H.264 encoder | Runs in parallel |

- 30 pictures per second with the H.264 view. No skip in 62 seconds.
- Without the view, it takes about 15 to 20 % of the two CPUs.

## Build and run

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

`run` sends the app to `/home/debian/work/camera_detect`. If there is no model, it copies the model of the stock system. Then it starts the app.

While it runs, open <http://127.0.0.1:8080/> on the computer. Ctrl-C ends it. Tested with Chrome and Firefox. The video appears 0.1 to 0.2 seconds after it arrives.

[Build and run an app](app_basics.md) explains the commands.

### Run directly on the board

```bash
cd /home/debian/work/camera_detect
./camera_detect --port 8080 yolo11n.axmodel
```

Then only the board itself can open the page. To open it from the computer, run `adb forward tcp:8080 tcp:8080` on the computer.

## Options

Run without arguments, the app prints all options.

| Option | Meaning |
|---|---|
| `--port N` | Shows the video at `http://127.0.0.1:N/` |
| `--address A` | Lets other computers see it, too, at this address of the board (`0.0.0.0` means all) |
| `--frames N` | Ends after N pictures |
| `--threshold T` | Lowest score, 0 to 1 (default 0.45) |
| `--save FILE` | Saves the last picture with its boxes as JPEG |
| `--tuning FILE` | ISP settings for this camera |

!!! warning "`--address 0.0.0.0` has no password"
    **Everyone** in the network can see the camera's video.

## Output

Each line has the picture's number and the objects found. `[left top right bottom]` is in pixels of the 4K picture.

```
486  person 0.58 [1537 17 2511 682]
```

## Change the model

The default model sees the picture at 320x180, so it misses small or distant objects. A 640x640 model finds more of them, but is slightly too slow for 30 pictures per second (detection 12.9 ms; with scaling, 35 ms per picture).

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect -DMODEL=models/out/yolo11n-640-npu2.axmodel
llm630 cmake --build build/camera_detect --target run
```

YOLO26 models work, too. [Model conversion](model_conversion.md) explains how to make a model.

## Things to know

- In a dark room, the automatic exposure takes longer for each picture, so the rate falls. 11 to 25 pictures per second were seen at night.
- Only one program can use the camera and the NPU at a time.
