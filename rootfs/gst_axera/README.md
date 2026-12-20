# GStreamer parts for the AX630C

Part of the [root file system](../README.md); its `build.sh` builds and installs them.

| Element | |
|---|---|
| `axcamerasrc` | Pictures of the SC850SL through the ISP: NV12, 3840x2160, up to 30 per second |
| `axh264enc` | The hardware's H.264 encoder: NV12, `bitrate` (kbit/s), `gop-size` |

```bash
gst-launch-1.0 -e axcamerasrc num-buffers=300 ! axh264enc bitrate=20000 ! h264parse ! mp4mux ! filesink location=camera.mp4
```

The encoder reads the camera's picture where it is, without a copy. Other elements work too: they see
ordinary memory, and pictures from them are copied for the encoder.
`GST_DEBUG=axh264enc:6` shows which pictures are copied.

**Tested 2026-12-20:** 600 pictures in 4K without a copy or a skip. In an earlier run, the process took 18 %
of one CPU. The room was dark, so the camera sent fewer than 30 per second.

## In an app

Elements can draw into the picture between camera and encoder. With OpenCV, ten boxes with text took 6 to 9 ms
in 4K, and the CPU's cache 2 to 5 ms more. There are two ways without copying the picture:

- **Pad probe:** `gst_buffer_make_writable()`, then `gst_video_frame_map()` for reading and writing.
- **appsink and appsrc:** appsink keeps a reference to its last buffer, so `gst_video_frame_map()` for writing
  copies the picture. Map the memory instead: `gst_memory_map(gst_buffer_peek_memory(buffer, 0), ...)`. Do this
  only if nobody else, such as the other branch of a `tee`, uses the picture. Set `async=false` on the sinks, or
  the pipeline waits for pictures that the app has not sent yet.

For calls of Axera's SDK, such as scaling for the NPU, link to `libaxbuffer.so`: `ax::GetPicture(buffer)` in
[axbuffer.h](src/axbuffer.h) gives the SDK's description of a picture, and `ax::GetSdk()` the started SDK.

Only one program can use the camera at a time.

## Build alone

```bash
source apps/llm630-dev
llm630 cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera
llm630 cmake --build build/gst_axera
```
