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

## Stripes from lamps

Lamps that blink make stripes in the picture. The camera avoids them with an exposure that is a multiple of 10 ms, for
mains with 50 Hz. Where they have 60 Hz, use `axcamerasrc mains-frequency=60`. In light so bright that 10 ms give a
picture 2.5 times too bright, the exposure gets shorter and stripes can appear.

Measured 2026-12-20 with a light that blinked 298 times per second: the stripes had 1.9 % of the brightness at 8.4 ms
before, and 0.05 to 0.2 % now.

## In an app

Elements can draw into the picture between camera and encoder. With OpenCV, ten boxes with text took 6 to 9 ms
in 4K, and the CPU's cache 2 to 5 ms more. There are two ways without copying the picture, as long as nothing
else holds the buffer:

- **Pad probe:** `gst_buffer_make_writable()`, then `gst_video_frame_map()` for reading and writing. After a
  `tee` the other branch holds the buffer too: `gst_buffer_make_writable()` then duplicates the buffer with the
  same memory, and mapping it for writing copies the picture (seen with GStreamer 1.24.2 on a computer, not
  measured on the board).
- **appsink and appsrc:** appsink keeps a reference to the buffer that it hands out, also with
  `enable-last-sample=false`, so the buffer is not writable. After `gst_buffer_make_writable()`,
  `gst_video_frame_map()` for writing copies the picture. Map the memory instead:
  `gst_memory_map(gst_buffer_peek_memory(buffer, 0), ...)`. Do this only if nobody else, such as the other
  branch of a `tee`, uses the picture. Set `async=false` on the sinks, or the pipeline waits for pictures that
  the app has not sent yet.

For calls of Axera's SDK, such as scaling for the NPU, link to `libaxbuffer.so`: `ax::GetPicture(buffer)` in
[axbuffer.h](src/axbuffer.h) gives the SDK's description of a picture, and `ax::GetSdk()` the started SDK.

Only one program can use the camera at a time.

## Build alone

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera
llm630 cmake --build build/gst_axera
```
