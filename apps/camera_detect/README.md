# camera_detect

Finds objects in the picture of the SC850SL camera with YOLO11n on the NPU and shows them in a web
browser, under the [6.18 kernel](../../kernel/6.18/README.md#axeras-drivers) with Axera's drivers and SDK.

**Tested 2026-12-20:** 30 frames per second with the H.264 browser view, up to 62 s at a time, without a
skip. An older version with JPEG ran for 195 s. Without the view it takes about 15 to 20 % of the two CPUs.

| Step | Done by | Time per frame |
|---|---|---|
| Colours, exposure, white balance (3840x2160) | ISP | |
| Shrink to 1280x720, then to 320x180 RGB in the model's input | VPP, TDP | 21.9 ms |
| Detection | NPU; the CPU decodes the boxes | 3.1 ms |
| H.264 for the browser, 1280x720, 4 Mbit/s | H.264 encoder | in parallel |

## Build

Put Axera's SDK in `kernel/6.18/dl/` as the kernel's README says. Then:

```bash
kernel/6.18/build.sh fetch  # once: the compiler
kernel/6.18/build.sh sdk    # once: headers and libraries of the SDK
cmake -S apps/camera_detect -B build/camera_detect -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/aarch64-toolchain.cmake
cmake --build build/camera_detect
cmake --install build/camera_detect --prefix build/camera_detect/board
```

Copy the directory `board` to the board. It has the program and the SDK's libraries, which may not be
redistributed. The program does not use the older libraries in the board's `/opt/lib`.

## Run

Load Axera's modules as the kernel's README says. The model is already on the board.

```bash
./camera_detect --port 8080 /opt/m5stack/data/yolo11n/yolo11n.axmodel
```

Only the board itself can open the page. To see it on a computer with USB, run
`adb forward tcp:8080 tcp:8080` there and open <http://127.0.0.1:8080/>. Chrome and Firefox work;
they show the video 0.1 to 0.2 s after it arrives. `--address 0.0.0.0` shows the camera's picture to
**everyone** in the network, without a password.

Each line of the output has the frame's number and the objects, with `[left top right bottom]` in pixels
of the 4K picture: `486  person 0.58 [1537 17 2511 682]`. `--save FILE` writes the last frame with its boxes
as JPEG. Run without arguments for all options.

The model sees the picture at 320x180, so small or distant objects are missed. A
[640x640 model](../../models/README.md) finds more of them, but is slightly too slow for 30 pictures per second.

In a dark room the automatic exposure takes longer pictures, and the rate falls: 11 to 25 per second
were seen at night.
