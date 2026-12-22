# GStreamer elements

Debian has elements that let GStreamer use the camera and the H.264 encoder of this board. The source is in `rootfs/gst_axera/`, and `rootfs/build.sh` builds and installs them.

| Element | Description |
|---|---|
| `axcamerasrc` | Pictures of the SC850SL through the ISP. NV12, 3840x2160, up to 30 pictures per second |
| `axh264enc` | The hardware's H.264 encoder. The input is NV12 |

```mermaid
flowchart LR
  C["axcamerasrc<br>NV12, 3840x2160"] --> E["axh264enc<br>H.264"]
  E --> P["h264parse"]
  P --> M["mp4mux"]
  M --> F["filesink"]
```

## Try it

This records 300 pictures (10 seconds) of the camera's 4K video as MP4.

```bash
gst-launch-1.0 -e axcamerasrc num-buffers=300 ! axh264enc bitrate=20000 ! h264parse ! mp4mux ! filesink location=camera.mp4
```

The encoder reads the camera's picture where it is and does not copy it. In the test of 2026-12-20, it processed 600 pictures in 4K without a copy or a skip. In an earlier test, the process took 18 % of one CPU.

You can combine them with other elements, too. Other elements see ordinary memory, and pictures that other elements make are copied before the encoder. `GST_DEBUG=axh264enc:6` shows which pictures were copied.

## Properties

### axcamerasrc

The output is `video/x-raw, format=NV12, width=3840, height=2160, framerate=30/1`.

| Property | Default | Meaning |
|---|---|---|
| `mains-frequency` | 50 | Frequency of the mains (50 or 60). Avoids stripes from lamps. 0 does nothing |
| `tuning` | empty | File with the ISP settings. If empty, the settings in the sensor's library |

### axh264enc

The input is NV12, with a width of 136 to 3840 and a height of 136 to 2160 (both even). The output is an H.264 byte stream (High profile).

| Property | Default | Meaning |
|---|---|---|
| `bitrate` | 8000 | Bit rate in kbit/s (64 to 100000) |
| `gop-size` | 60 | Number of pictures from one key picture to the next (1 to 3600) |

## Stripes from lamps

Lamps that blink make stripes in the picture. The camera avoids them with an exposure time that is a multiple of 10 ms. This fits mains with 50 Hz. Where the mains have 60 Hz, use `axcamerasrc mains-frequency=60`.

In light so bright that an exposure of 10 ms gives a picture 2.5 times too bright or more, the exposure gets shorter than that, and stripes can appear.

Measured 2026-12-20 with a light that blinked 298 times per second. Before the fix, the stripes had 1.9 % of the brightness at an exposure of 8.4 ms. After the fix, they have 0.05 to 0.2 %.

## Use from an app

You can draw into the picture between the camera and the encoder. Drawing ten boxes with text into a 4K picture with OpenCV took 6 to 9 ms. Handling the CPU's cache takes 2 to 5 ms more.

There are two ways to draw without copying the picture.

- **Pad probe**: After `gst_buffer_make_writable()`, map the picture with `gst_video_frame_map()` for reading and writing.
- **appsink and appsrc**: appsink keeps a reference to its last buffer, so `gst_video_frame_map()` for writing copies the picture. Map the memory directly instead: `gst_memory_map(gst_buffer_peek_memory(buffer, 0), ...)`. Do this only if nobody else, such as the other branch of a `tee`, uses the picture. Set `async=false` on the sinks. Without it, the pipeline keeps waiting for pictures that the app has not sent yet.

To call functions of Axera's SDK, such as scaling for the NPU, link to `libaxbuffer.so`. `ax::GetPicture(buffer)` in [axbuffer.h](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/rootfs/gst_axera/src/axbuffer.h) returns the SDK's description of the picture. `ax::GetSdk()` returns the initialized SDK.

[webrtc_detect](webrtc_detect.md) is an app made this way.

## Build alone

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera
llm630 cmake --build build/gst_axera
```

## Things to know

- Only one program can use the camera at a time.
- In a dark place, the camera sends fewer than 30 pictures per second.
