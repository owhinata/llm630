# LLM630 Compute Kit Development Guide

This guide describes a development environment that runs Linux 6.18 and Debian 13 on the [M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit) (Axera AX630C). It explains how to build the kernel and Debian and install them on the board, and how to build and run apps.

The board ships with Linux 4.19 and Ubuntu 22.04. Axera provides its drivers only for Linux 4.19. [This repository](https://github.com/owhinata/llm630) implements the [OS abstraction layer (OSAL)](technical/axera_osal.md) between the drivers and the kernel for Linux 6.18, and relinks Axera's drivers so that they run on Linux 6.18. It also contains sample apps and GStreamer elements that use these drivers.

## Supported and tested features

Tested on the board in December 2026. The performance figures are the values measured in those tests.

| Feature | What was tested |
|---|---|
| Camera (SC850SL) | 3840 × 2160 through the hardware ISP, up to 30 fps (frames per second) |
| H.264 | Encodes the camera's 4K video at 30 fps with GStreamer, without copying frames (zero-copy) |
| Object detection | YOLO26 on the NPU. With YOLO26n (480 × 480), detection takes 5.7 ms per frame (NPU inference + post-processing on the CPU). A browser can show the video with the bounding boxes drawn on it (WebRTC) |
| Large language model (LLM) | Qwen2.5 0.5B on the NPU, 11 tokens/s |
| System | Linux 6.18.70, Debian 13. eMMC, microSD, Wi-Fi (2.4 GHz), USB (adb), SSH. Boots in about 20 seconds |

The following features are unsupported or untested.

- Ethernet, Bluetooth, audio and the video decoder are untested.
- Display output is not supported.
- M5Stack's StackFlow does not run on Debian. The stock system stays on the board, so you can use StackFlow after you switch the [boot slot](setup/boot_slots.md).

## Overview

You build on a computer and install the build artifacts on the board over USB (adb). The computer sees the board as an adb device named `llm630`.

```mermaid
flowchart LR
  subgraph PC["Computer (x86-64, Docker)"]
    direction TB
    K["kernel/6.18/build.sh<br>Kernel, drivers and the SDK's libraries"]
    R["rootfs/build.sh<br>Debian 13"]
    I["install.sh"]
    M["models/build.sh<br>Models for the NPU"]
    A["llm630 cmake<br>Apps"]
    K --> I
    R --> I
    M --> A
  end
  subgraph B["LLM630 Compute Kit"]
    direction TB
    SA["Slot A<br>Linux 6.18 + Debian 13"]
    SB["Slot B<br>Stock Linux 4.19 + Ubuntu 22.04"]
  end
  I -- "USB (adb)" --> SA
  A -- "USB (adb): deploy, run" --> SA
```

The software on the board consists of the following layers.

```mermaid
flowchart TB
  APP["Apps<br>webrtc_detect, camera_detect, npu_llm"]
  GST["GStreamer elements<br>axcamerasrc, axh264enc"]
  SDK["Libraries of the Axera SDK (/opt/axera/lib)"]
  DRV["Axera's drivers (ax_*.ko) and the OS abstraction layer for Linux 6.18 (OSAL, ax_osal)"]
  LNX["Linux 6.18"]
  HW["AX630C: ISP, NPU, encoders, camera"]
  APP --> GST --> SDK
  APP --> SDK
  SDK --> DRV --> LNX --> HW
```

The repository does not contain Axera's SDK, drivers or libraries. Users get them from Axera's distribution source and include them at build time.

## Getting started

1. Follow [Build and install](setup/getting_started.md) to build the kernel and Debian and install them on the board.
2. Follow [Connecting to the board](setup/connections.md) to connect to the board. If needed, follow [Wi-Fi and microSD](setup/wifi_sd.md) to set up Wi-Fi and the microSD card.
3. Follow [Build and run an app](development/app_basics.md) to run a sample app.

```bash
# first, put Axera's SDK in kernel/6.18/dl/
kernel/6.18/build.sh       # kernel, drivers and the SDK's libraries
rootfs/build.sh            # Debian 13
./install.sh check         # show the state of the board (changes nothing)
./install.sh install       # install on the board (asks for confirmation)

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

## Pages

| Category | Pages |
|---|---|
| **Setup** | [Build and install](setup/getting_started.md), [Connecting to the board](setup/connections.md), [Wi-Fi and microSD](setup/wifi_sd.md), [Boot slots and recovery](setup/boot_slots.md) |
| **Development** | [Build and run an app](development/app_basics.md), [camera_detect](development/camera_detect.md), [webrtc_detect](development/webrtc_detect.md), [npu_llm](development/npu_llm.md), [GStreamer elements](development/gstreamer.md), [Model conversion](development/model_conversion.md), [Train and convert a head detection model](development/head_detector.md) |
| **Technical** | [Board overview](technical/board.md), [Boot flow](technical/boot_flow.md), [The Linux 6.18 kernel](technical/kernel_6.18.md), [Using Axera's drivers on Linux 6.18 (OSAL)](technical/axera_osal.md), [Thermal throttling](technical/thermal.md), [The Debian root file system](technical/rootfs.md), [GStreamer element internals](technical/gstreamer_elements.md), [Quantization and accuracy](technical/quantization.md), [Duplicate detections in YOLO26](technical/yolo26_double_boxes.md), [Super-resolution study](technical/super_resolution.md) |

## License

The files in the repository are licensed under the MIT license. Files that carry a different license notice, such as the code for the kernel, follow that notice (the code for the kernel is GPL-2.0). Axera's SDK, drivers and libraries may not be redistributed. Neither may `rootfs.tar` and the driver modules, which are built from them.
