# LLM630 Compute Kit Guide

This is the guide to a development environment that runs Linux 6.18 and Debian 13 on the [M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit) (Axera AX630C).

The board comes with Linux 4.19 and Ubuntu 22.04, and Axera's drivers exist only for that kernel. [This repository](https://github.com/owhinata/llm630) links them again for 6.18, and has apps and GStreamer elements that use them.

## What works

Tested on the board in December 2026.

| | |
|---|---|
| Camera (SC850SL) | 3840x2160 through the hardware ISP, up to 30 pictures per second |
| H.264 | The camera's 4K pictures at 30 per second with GStreamer, without copying them |
| Object detection | YOLO26 on the NPU. YOLO26n (480x480) takes 5.7 ms per picture. You can watch the video with the boxes in a browser (WebRTC) |
| Language model | Qwen2.5 0.5B on the NPU, 11 tokens per second |
| System | Linux 6.18.70, Debian 13. eMMC, microSD, Wi-Fi (2.4 GHz), USB (adb), SSH. Starts in about 20 seconds |

The following do not work, or are not tested.

- Ethernet, Bluetooth, audio and the video decoder are not tested.
- Display output is not supported.
- M5Stack's StackFlow does not run on Debian. The stock system stays, so you can use it when you switch the [boot slot](setup/boot_slots.md).

## Overview

You build on a computer and put the results on the board over USB (adb). The computer sees the board as an adb device with the name `llm630`.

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

On the board, the following layers run on top of each other.

```mermaid
flowchart TB
  APP["Apps<br>webrtc_detect, camera_detect, npu_llm"]
  GST["GStreamer elements<br>axcamerasrc, axh264enc"]
  SDK["Libraries of the Axera SDK (/opt/axera/lib)"]
  DRV["Axera's drivers (ax_*.ko) and the layer that links them to 6.18 (ax_osal)"]
  LNX["Linux 6.18"]
  HW["AX630C: ISP, NPU, encoders, camera"]
  APP --> GST --> SDK
  APP --> SDK
  SDK --> DRV --> LNX --> HW
```

Axera's SDK, drivers and libraries are not in the repository. Users get them from Axera's distribution source and include them at build time.

## Getting started

1. Follow [Setup](setup/getting_started.md) to build the kernel and Debian and put them on the board.
2. Set up [Connecting to the board](setup/connections.md) and [Wi-Fi and microSD](setup/wifi_sd.md).
3. Run a sample with the steps in [Build and run an app](development/app_basics.md).

```bash
kernel/6.18/build.sh       # kernel, drivers and the SDK's libraries
rootfs/build.sh            # Debian 13
./install.sh install       # put them on the board (asks for confirmation)

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

## Pages

| | |
|---|---|
| **Setup** | [Build and install](setup/getting_started.md), [Connecting to the board](setup/connections.md), [Wi-Fi and microSD](setup/wifi_sd.md), [Boot slots and recovery](setup/boot_slots.md) |
| **Development** | [Build and run an app](development/app_basics.md), [camera_detect](development/camera_detect.md), [webrtc_detect](development/webrtc_detect.md), [npu_llm](development/npu_llm.md), [GStreamer elements](development/gstreamer.md), [Model conversion](development/model_conversion.md), [Head detector](development/head_detector.md) |

## License

The repository's files are under the MIT license. Files marked otherwise, such as the code for the kernel, follow that marking (the code for the kernel is GPL-2.0). Axera's SDK, drivers and libraries may not be redistributed. The same holds for what is built from them, such as `rootfs.tar` and the driver modules.
