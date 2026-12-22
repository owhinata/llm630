# GStreamer elements

The Debian system has GStreamer elements installed for the camera and the H.264 encoder of this board. The source is in `rootfs/gst_axera/`. `rootfs/build.sh` builds the elements and installs them into the root file system.

| Element | Description |
|---|---|
| `axcamerasrc` | Outputs the SC850SL video processed by the ISP. NV12, 3840 × 2160, up to 30 fps (frames per second) |
| `axh264enc` | The hardware H.264 encoder. The input is NV12 |

```mermaid
flowchart LR
  C["axcamerasrc<br>NV12, 3840 × 2160"] --> E["axh264enc<br>H.264"]
  E --> P["h264parse"]
  P --> M["mp4mux"]
  M --> F["filesink"]
```

## Basic usage

The following command records 300 frames (10 seconds at 30 fps) of the camera's 4K video to an MP4 file.

```bash
gst-launch-1.0 -e axcamerasrc num-buffers=300 ! axh264enc bitrate=20000 ! h264parse ! mp4mux ! filesink location=camera.mp4
```

In this pipeline, the encoder reads the camera's output buffers directly and does not copy the frames (zero-copy). In the measurement on 2026-12-20, the pipeline processed 600 frames in 4K with no copies and no dropped frames. In an earlier measurement, the process used 18 % of one CPU.

You can combine `axcamerasrc` and `axh264enc` with other elements, too. The camera's buffers can be mapped as ordinary memory. `axh264enc` copies frames made by other elements into hardware memory before it encodes them. The log of `GST_DEBUG=axh264enc:6` shows which frames were copied.

## Properties

### axcamerasrc

The output is `video/x-raw, format=NV12, width=3840, height=2160, framerate=30/1`.

| Property | Default | Meaning |
|---|---|---|
| `mains-frequency` | 50 | Mains frequency in Hz (50 or 60). Suppresses flicker (banding from lamps that blink). 0 disables the flicker suppression |
| `tuning` | empty | ISP settings file. If empty, the settings in the sensor library are used |

### axh264enc

The input is NV12, with a width of 136 to 3840 and a height of 136 to 2160 (both even). The output is an H.264 byte stream (High profile).

| Property | Default | Meaning |
|---|---|---|
| `bitrate` | 8000 | Bitrate in kbit/s (64 to 100000) |
| `gop-size` | 60 | GOP length: the number of frames from one keyframe to the next (1 to 3600) |

## Flicker (banding from lamps)

Under lamps that blink, bands (flicker) appear in the image. `axcamerasrc` suppresses flicker by keeping the exposure time at a multiple of 10 ms. The 10 ms is the default and matches 50 Hz mains. In regions with 60 Hz mains, set `axcamerasrc mains-frequency=60`.

In a very bright environment, where an exposure of 10 ms makes the image at least 2.5 times brighter than the target, the exposure time becomes shorter than 10 ms. Flicker can then appear.

Measured on 2026-12-20 with a light source that blinked at 298 Hz. Before the fix, the bands had 1.9 % of the brightness at an exposure time of 8.4 ms. After the fix, they had 0.05 to 0.2 %.

## Use from an app

An app can draw shapes and text into the frame between the camera and the encoder. In the measurement, drawing ten bounding boxes with text into a 4K frame with OpenCV took 6 to 9 ms. Synchronizing the CPU cache (invalidating it on map and flushing it on unmap) took another 2 to 5 ms.

There are two ways to draw without copying the frame. Whether a copy occurs depends on factors such as the references to the buffer and whether its memory is writable.

### Pad probe

This method adds a pad probe to a pad between the camera and the encoder and draws into the buffers that pass. In the pad probe, do the following in order.

1. Call `gst_buffer_make_writable()` to get a writable buffer.
2. Call `gst_video_frame_map()` to map the frame for reading and writing.
3. Draw into the frame, then unmap it.

This method avoids the copy only when nothing else holds a reference to the buffer. In a pipeline with no branch between the camera and the encoder, a measurement of 300 frames showed no copies (2026-12-20).

On a pad after a `tee`, the other branches hold a reference to the same buffer. In this case, `gst_buffer_make_writable()` duplicates only the buffer structure, and the memory stays shared. Shared memory cannot be mapped for writing, so GStreamer copies the frame in the map of step 2 ([gst_buffer_map](https://gstreamer.freedesktop.org/documentation/gstreamer/gstbuffer.html#gst_buffer_map)). We confirmed this behavior with GStreamer 1.24.2 on a computer (2026-12-23). It was not measured on the board.

### appsink and appsrc

This method receives the buffers with appsink, draws in the app and sends the buffers to the encoder with appsrc.

In our measurements on the board (GStreamer 1.26.2) and on a computer (GStreamer 1.24.2), a buffer received from appsink was not writable, because appsink holds a reference to it as well. This was the same with `enable-last-sample=false` (board: 2026-12-20, computer: 2026-12-23). Calling `gst_buffer_make_writable()` on this buffer duplicates only the buffer structure, and the memory stays shared. Calling `gst_video_frame_map()` for writing after that copies the frame.

To avoid the copy, map the memory of the buffer directly. Do the following in order.

1. Call `gst_buffer_peek_memory(buffer, 0)` to get the memory of the buffer.
2. Call `gst_memory_map()` to map that memory for reading and writing.
3. Draw into the frame, then unmap it.

Steps 1 and 2 can be written as `gst_memory_map(gst_buffer_peek_memory(buffer, 0), ...)`.

This method has the following conditions.

- Map the memory directly only when nothing else, such as the other branch of a `tee`, uses the frame.
- Set `async=false` on the sink elements. Without it, the pipeline keeps waiting for frames that the app has not sent yet.

For a working example, see `apps/webrtc_detect/src/pipeline.cc` of [webrtc_detect](webrtc_detect.md). webrtc_detect scales down the frame that it receives from appsink with the VPP. It maps the buffer of the scaled frame with `gst_memory_map()`, draws into it and sends it to appsrc.

### Call Axera SDK functions

To call functions of Axera's SDK, such as scaling for the NPU, link to `libaxbuffer.so`. `ax::GetPicture(buffer)` in [axbuffer.h](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/rootfs/gst_axera/src/axbuffer.h) returns a pointer to the SDK structure (`AX_VIDEO_FRAME_T`) that describes the frame in the buffer. `ax::GetSdk()` returns the initialized SDK.

webrtc_detect uses these two functions, too.

## Standalone build

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera
llm630 cmake --build build/gst_axera
```

## Notes and limitations

- Only one program can use the camera at a time.
- In a dark place, the frame rate of the camera's output is lower than 30 fps.
