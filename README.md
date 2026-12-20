# llm630

Linux 6.18 and Debian 13 for the [M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)
(Axera AX630C), with the camera, the NPU and the video encoder working.

[日本語版はこちら](README_ja.md)

The board comes with Linux 4.19 and Ubuntu 22.04, and Axera's drivers exist only for that kernel. This
repository links them again for 6.18, and has apps and GStreamer elements that use them.

## What works

Tested on the board in December 2026:

| | |
|---|---|
| Camera (SC850SL) | 3840x2160 through the hardware ISP, up to 30 pictures per second |
| H.264 | The camera's 4K pictures at 30 per second with GStreamer, without copying them |
| Object detection | YOLO11n on the NPU, 3 ms per picture, shown in a browser |
| Language model | Qwen2.5 0.5B on the NPU, 11 tokens per second |
| System | eMMC, microSD, Wi-Fi, USB (adb), SSH; starts in about 20 seconds |

Not tested: Ethernet, Bluetooth, audio and the video decoder. There is no display output yet. M5Stack's
StackFlow does not run on this system.

## Contents

| Directory | |
|---|---|
| [`kernel/6.18/`](kernel/6.18/README.md) | The kernel, its device tree and Axera's drivers |
| [`rootfs/`](rootfs/README.md) | Debian 13: login, boot slots, installation |
| [`rootfs/gst_axera/`](rootfs/gst_axera/README.md) | GStreamer elements for the camera and the H.264 encoder |
| [`apps/camera_detect/`](apps/camera_detect/README.md) | Finds objects in the camera's picture and shows them in a browser |
| [`apps/npu_llm/`](apps/npu_llm/README.md) | Runs a language model on the NPU |
| [`models/`](models/README.md) | Makes models for the NPU from PyTorch |
| [`kernel/4.19/`](kernel/4.19/README.md) | Rebuilds the stock kernel; not needed for the rest |

## Build

You need Linux 6.7 or later on an x86-64 computer, with Docker, Git, curl, patch and Python 3. The compilers
are in containers or are downloaded.

1. Get `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` from Axera's
   [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) and put it in `kernel/6.18/dl/`.
2. Build in this order:

```bash
kernel/6.18/build.sh   # kernel, drivers and the SDK's libraries
rootfs/build.sh        # Debian with the drivers and GStreamer elements
apps/build.sh          # the apps
```

The results are in `build/`.

## Install

**This replaces the kernel on the eMMC. Back up its partitions first,** and keep the stock kernel in the other
slot: the board goes back to it when the new system does not start. There is no installation script yet. Read
[Boot slots](rootfs/README.md#boot-slots) and [Installation](rootfs/README.md#installation) before you write
anything.

## Run an app

With the board on USB and Debian running:

```bash
adb shell mkdir -p /home/debian/work/camera_detect
adb push build/camera_detect/board/. /home/debian/work/camera_detect/
adb shell
```

Each app's README says which model it needs and how to start it.

## License

Our files are under the [MIT license](LICENSE), except those marked otherwise: the code for the kernel is
GPL-2.0. Axera's SDK, drivers and libraries are not in this repository and may not be redistributed. That
includes everything built from them, such as `rootfs.tar` and the driver modules.
