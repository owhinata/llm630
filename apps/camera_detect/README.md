# camera_detect

Finds objects in the picture of the SC850SL camera with YOLO11 or YOLO26 on the NPU and shows them in a web
browser, under [our kernel](../../kernel/7.3/README.md) with Axera's drivers and SDK.

**Tested 2026-12-20, with Linux 6.18:** 30 frames per second with the H.264 browser view, up to 62 s at a time, without a
skip. An older version with JPEG ran for 195 s. Without the view it takes about 15 to 20 % of the two CPUs.

| Step | Done by | Time per frame |
|---|---|---|
| Colours, exposure, white balance (3840x2160) | ISP | |
| Shrink to 1280x720, then to 320x180 RGB in the model's input | VPP, TDP | 21.9 ms |
| Detection | NPU; the CPU decodes the boxes | 3.1 ms |
| H.264 for the browser, 1280x720, 4 Mbit/s | H.264 encoder | in parallel |

## Build and run

Needs Axera's SDK once: put it in `kernel/7.3/dl/` as the [top README](../../README.md#build) says and run `kernel/7.3/build.sh sdk`.
[Build and run an app](../../README.md#build-and-run-an-app) explains the commands.

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

`run` copies the app to `/home/debian/work/camera_detect`, with the model of the stock system when there is none,
and starts it. Open <http://127.0.0.1:8080/> on the computer while it runs; Ctrl-C ends it. On the board itself:

```bash
./camera_detect --port 8080 yolo11n.axmodel
```

Then only the board itself can open the page; `adb forward tcp:8080 tcp:8080` opens it to the computer.
Chrome and Firefox work; they show the video 0.1 to 0.2 s after it arrives. `--address 0.0.0.0` shows the camera's picture to
**everyone** in the network, without a password. The page is at the IPv4 address given with `--address`; with the
default, `127.0.0.1`, another computer cannot open it by the board's name, <http://llm630.local:8080/>
([Name](../../rootfs/README.md)). The test of 2026-12-24 used `0.0.0.0`, all IPv4 addresses; one address of the
board alone was not tested.

Each line of the output has the frame's number and the objects, with `[left top right bottom]` in pixels
of the 4K picture: `486  person 0.58 [1537 17 2511 682]`. `--save FILE` writes the last frame with its boxes
as JPEG. Run without arguments for all options.

The model sees the picture at 320x180, so small or distant objects are missed. A
[640x640 model](../../models/README.md) finds more of them, but is slightly too slow for 30 pictures per second.
Make it with `models/build.sh yolo models/dl/yolo11n.pt 640` and configure with
`-DMODEL=models/out/yolo11n-640-npu2.axmodel` to use it. YOLO26 models work, too.

In a dark room the automatic exposure takes longer pictures, and the rate falls: 11 to 25 per second
were seen at night.
