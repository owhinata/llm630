# llm630

Linux 7.3 and Debian 13 for the [M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)
(Axera AX630C), with the camera, the NPU and the video encoder working.

[日本語版はこちら](README_ja.md) | [Documentation](https://owhinata.github.io/llm630/en/)

The board comes with Linux 4.19 and Ubuntu 22.04, and Axera's drivers exist only for that kernel. This
repository links them again for 7.3, and has apps and GStreamer elements that use them.

## What works

Tested on the board in December 2026:

| | |
|---|---|
| Camera (SC850SL) | 3840x2160 through the hardware ISP, up to 30 pictures per second |
| H.264 | The camera's 4K pictures at 30 per second with GStreamer, without copying them |
| Object detection | YOLO26n on the NPU, 6 ms per picture; live video with the boxes in a browser (WebRTC) |
| Language model | Qwen2.5 0.5B on the NPU, 11 tokens per second |
| System | eMMC, microSD, Wi-Fi, USB (adb), SSH; starts in about 20 seconds |

The times were measured with Linux 6.18, the kernel of this system until 2026-12-24, and not again with 7.3.
With Linux 7.3.10, installed with `./install.sh install`, the board started in 18 seconds, the tests of the apps
on the board passed, and GStreamer encoded 18000 frames of the camera to H.264 in one run of 22 minutes
(2026-12-24; in a dark room the camera gives fewer pictures per second, 12 for most of that run).

Not tested: Ethernet, Bluetooth, audio and the video decoder. There is no display output yet. M5Stack's
StackFlow does not run on this system.

## Contents

| Directory | |
|---|---|
| [`kernel/7.3/`](kernel/7.3/README.md) | The kernel, its device tree and Axera's drivers |
| [`kernel/6.18/`](kernel/6.18/README.md) | The same with Linux 6.18, for a board that has this system already; its page also has what both kernels share |
| [`rootfs/`](rootfs/README.md) | Debian 13: login, boot slots, installation |
| [`rootfs/gst_axera/`](rootfs/gst_axera/README.md) | GStreamer elements for the camera and the H.264 encoder |
| [`apps/webrtc_detect/`](apps/webrtc_detect/README.md) | Finds objects in the camera's picture and shows the video in browsers, with GStreamer and WebRTC |
| [`apps/camera_detect/`](apps/camera_detect/README.md) | The same with only Axera's SDK, to test it |
| [`apps/npu_llm/`](apps/npu_llm/README.md) | Runs a language model on the NPU |
| [`apps/onnxruntime_benchmark/`](apps/onnxruntime_benchmark/README.md) | Measures models on the NPU with ONNX Runtime's benchmark; has the execution provider for the NPU |
| [`models/`](models/README.md) | Makes models for the NPU from PyTorch and ONNX |
| [`kernel/4.19/`](kernel/4.19/README.md) | Rebuilds the stock kernel; not needed for the rest |
| `tests/` | Tests of `install.sh` and of the clock code of the OSAL (`kernel/6.18`, `kernel/7.3`) that run on the computer, without a board |

## Build

You need Linux 6.7 or later on an x86-64 computer, with Docker, Git, curl, patch and Python 3. The compilers
are in containers or are downloaded.

1. Get `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` from Axera's
   [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) and put it in `kernel/7.3/dl/`.
2. Build in this order:

```bash
kernel/7.3/build.sh    # kernel, drivers and the SDK's libraries
rootfs/build.sh        # Debian with the drivers and GStreamer elements
```

The results are in `build/`.

## Install

Connect the board's USB-C port for data (OTG) to the computer; `adb devices` must show one device.

```bash
./install.sh check      # what is on the board; changes nothing
./install.sh install    # about 3 minutes
```

**This replaces the kernel on the eMMC. Use it only on the LLM630 Compute Kit, and do not switch the board off
until it is done.** It asks before it writes, and:

- saves the boot partitions in `backups/` on the computer. Keep the first backup: it has the stock kernel.
- keeps the stock system. Its kernel goes to the second [boot slot](rootfs/README.md#boot-slots), which starts by
  itself when the new system does not.
- puts Debian into its own directory. Run it again to update; `/home`, Wi-Fi networks and SSH host keys are
  kept, other changes to Debian are not.

After the installation, set up [Wi-Fi and the microSD card](rootfs/README.md).

`./install.sh restore backups/DATE` writes the kernel and the device tree of a backup back to slot A, and the
modules of that kernel when the backup has them. With the first backup, the stock system starts after a restart.
Slot B and the rest of the root file system are not restored: `/debian13` and `/debian13.old` stay.

`./install.sh kernel 6.18` replaces only the kernel of the installed Debian with [Linux 6.18](kernel/6.18/README.md),
after `kernel/6.18/build.sh` (with the SDK in `kernel/6.18/dl/`, too); `./install.sh kernel 7.3` goes back. It saves
the kernel and the device tree of slot A and the modules of that kernel in `backups/` and asks before it writes. The
modules of both kernels stay on the board.

## Build and run an app

With the board on USB and Debian running:

```bash
source apps/llm630.sh                                      # once per shell, bash or zsh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # build only
llm630 cmake --build build/camera_detect --target deploy  # copy what changed to /home/debian/work/camera_detect
llm630 cmake --build build/camera_detect --target run     # deploy and run; Ctrl-C ends it
llm630 ctest --test-dir build/camera_detect               # all tests; -LE board: only those without the board
```

`llm630` runs any command in the container that has the compiler and the board's libraries, in every directory of
this repository. The container shares the computer's network, to reach the board through the computer's adb server.
Put the `source` line with the full path in `~/.bashrc` to always have it.

Options for the first `cmake`: `-DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'` changes what `run` runs, and
`-DMODEL=FILE` uses a model of the computer instead of the stock one. The stock model is copied only if the app's
directory on the board has no file of its name, so give your own model another name than `yolo11n.axmodel`.

### OpenCV and GStreamer in an app

```cmake
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(myapp PRIVATE ${OpenCV_LIBS} PkgConfig::GST)
```

Of OpenCV, only `core` and `imgproc` are installed. Another module, such as `imgcodecs`, needs two packages:
`libopencv-imgcodecs-dev:arm64` in `rootfs/Dockerfile` to build, and `libopencv-imgcodecs410` in `rootfs/packages`
for the board; on an installed board, use `sudo apt install`.

## License

Our files are under the [MIT license](LICENSE), except those marked otherwise: the code for the kernel is
GPL-2.0. Axera's SDK, drivers and libraries are not in this repository and may not be redistributed. That
includes everything built from them, such as `rootfs.tar` and the driver modules.
