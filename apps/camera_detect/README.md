# camera_detect

Finds objects in the picture of the SC850SL camera with YOLO11n on the NPU, under the
[6.18 kernel](../../kernel/6.18/README.md). It uses open drivers only, not Axera's libraries.

**Tested 2026-12-19:** 30 frames per second, 900 frames without a skip, with about 90 % of one CPU
(of two). Colour conversion takes 18 ms and detection 3 ms per frame.

There is no driver for the ISP, so the CPU makes the colours (`isp.cc`): it shrinks the 3840x2160 raw
frame to 320x180 by averaging two lines of colour cells per pixel, then corrects the black level, white
balance, saturation and gamma. White balance and exposure follow the picture. The colours are not
calibrated, and noise and lens distortion are not corrected.

## Build

Run `kernel/build.sh` and `kernel/6.18/build.sh prepare` first; they provide the compiler and the NPU
driver's header.

```bash
cmake -S apps/camera_detect -B build/camera_detect -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/aarch64-toolchain.cmake
cmake --build build/camera_detect
```

## Run

Load the camera modules as the kernel's README says, and `onekvm_ax630c_npu.ko`. The model is already on
the board.

```bash
./camera_detect --frames 300 --save last.bmp /opt/m5stack/data/yolo11n/yolo11n.axmodel
```

Each line has the frame's number and the objects, with `[left top right bottom]` in pixels of the 4K
picture: `486  person 0.58 [1537 17 2511 682]`. `--save` writes the last frame with its boxes at 960x540.
`--raw FILE` uses a raw frame from a file instead of the camera. Run without arguments for all options.

The model sees the picture at 320x180, so small or distant objects are missed.
