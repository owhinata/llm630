# GStreamer element internals

`axcamerasrc` and `axh264enc` are the elements that give GStreamer access to the camera and the encoder of this board. This page explains their implementation. The key point is zero-copy: a camera frame stays in hardware memory, is wrapped in a GStreamer buffer and reaches the encoder without being copied. In the measurement on 2026-12-20, the elements processed 600 frames in 4K with no copies and no dropped frames.

[GStreamer elements](../development/gstreamer.md) explains how to use the elements and lists their properties.

## Structure

The source is in `rootfs/gst_axera/src/`.

| File | Build output | Contents |
|---|---|---|
| `axbuffer.cc`, `axbuffer.h` | `libaxbuffer.so` | Wraps Axera frames in GStreamer buffers. Also contains the SDK initialization |
| `camerasrc.cc` | The plugin `libgstaxera.so` | `axcamerasrc` |
| `h264enc.cc` | Same as above | `axh264enc` |
| `plugin.cc` | Same as above | Registration of the two elements |

- `libaxbuffer.so` is installed in `/usr/local/lib`, and the plugin in the GStreamer plugin directory. `rootfs/build.sh` builds them and installs them into the Debian root file system.
- The code that opens the camera is the source of [camera_detect](../development/camera_detect.md) (`camera.cc`, `sdk.cc`), compiled into `libaxbuffer.so` unchanged. The SDK memory is allocated to fit the camera frames, so the camera code is in this library, too.
- Apps can link to `libaxbuffer.so`, too. This lets the elements and the app share one SDK.

## Data flow

```mermaid
flowchart LR
  SRC["axcamerasrc<br>Wraps the frame that the ISP wrote<br>in a GstBuffer"] -- "only a reference to the frame" --> MID["App, tee, etc.<br>Maps the frame from the CPU to draw"]
  MID --> ENC["axh264enc<br>Passes the physical address of the frame<br>to the encoder"]
  OTHER["Frames made by other elements<br>Ordinary memory"] -- "copied and passed" --> ENC
  ENC -- "H.264 data" --> OUT["h264parse, etc."]
```

The frames are in memory that the drivers manage (2.5 GiB outside the memory that Linux manages). The ISP, the scaler, the NPU and the encoder pass frames to each other by physical addresses in this memory. A `GstBuffer` that flows between the elements only refers to the frame. When the last reference is released, the frame returns to the camera.

## Wrapping a frame in a GstBuffer (libaxbuffer)

[axbuffer.cc](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/axbuffer.cc) implements its own allocator. The name of the memory type is `AxeraMemory`.

| Function | Description |
|---|---|
| [ax::Wrap()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/axbuffer.cc#L133) | Makes a `GstBuffer` with one `GstMemory` from one NV12 frame. Sets the stride (the number of bytes per row) and the plane offsets in the `GstVideoMeta`. Also takes a release function to call when the frame is no longer needed |
| [ax::GetPicture()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/axbuffer.cc#L155) | Gets the SDK structure (`AX_VIDEO_FRAME_T`) that describes the frame from a buffer. Returns a null pointer for a buffer that is not Axera memory and for a buffer that holds only part of a frame |
| [ax::GetSdk()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/axbuffer.cc#L121) | Returns the SDK of the process. Initializes it on the first call and shuts it down when no reference remains |

### Access from the CPU

Other elements can map this buffer as ordinary memory. The allocator then behaves as follows.

- **It maps the memory with the CPU cache enabled.** Reading this memory from the CPU took 9.3 ms per MB without the cache and 0.65 ms with the cache (measured on 2026-12-20). A 4K frame is about 12 MB, so access without the cache is too slow for 30 fps (frames per second).
- **On map**, it invalidates the CPU cache. The CPU may already have read the content from before the hardware wrote the frame.
- **On unmap after a map for writing**, it writes the content of the CPU cache out to memory (flush). Without the flush, what was drawn does not reach the encoder.
- The hardware reuses a small number of blocks. The allocator maps each block only once and keeps the mapping.

Drawing into a 4K frame with OpenCV took the following times (measured on 2026-12-20).

| Processing | Time |
|---|---|
| Map (cache invalidation) | 1.1 to 2.1 ms |
| Drawing 10 bounding boxes with text | 5.4 to 9.4 ms |
| Unmap (cache flush) | 1.0 to 2.4 ms |
| For reference: copying one 4K frame | about 33 ms |

### Duplicated buffers

GStreamer sometimes duplicates a buffer to make one that differs only in its timestamps or flags. To keep the frame itself from being copied, the allocator returns a read-only memory that refers to the same frame ([Share()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/axbuffer.cc#L66)). On an attempt to write to a frame that has other references, GStreamer copies the frame at that moment (copy-on-write).

## axcamerasrc

[camerasrc.cc](https://github.com/owhinata/llm630/blob/787183788ec3fea89220798f775ba91c1a890dce/rootfs/gst_axera/src/camerasrc.cc) is a live source element derived from `GstPushSrc`.

- **Start and stop**: The element opens the camera on start and closes it on stop. Each buffer also holds a reference to the camera, so the camera stays open until the last frame has been returned.
- **Frame acquisition**: The element waits 100 ms at a time. If no frame arrives in 31 consecutive waits (about 3.1 seconds), it reports an error. When the pipeline stops, the element leaves the acquisition loop between these waits.
- **Timestamps**: A camera frame carries its capture time on the SDK clock. The element computes the difference from the current time (the time elapsed since capture), subtracts it from the time on the GStreamer clock and uses the result as the buffer timestamp.
- **Missing frames**: If the frame numbers are not consecutive, the element logs a warning and sets the discontinuity flag (`GST_BUFFER_FLAG_DISCONT`) on the buffer.
- **Latency**: The element reports about 66 ms downstream, as the time from the middle of the exposure until the frame is complete.
- **Memory**: The camera pool holds 6 frames. If downstream keeps holding many frames, the camera has fewer frames to use.

The output format is fixed at NV12, 3840 × 2160, 30 fps. In a dark place, the automatic exposure lengthens the exposure time, so the actual frame rate is lower than 30 fps.

## axh264enc

[h264enc.cc](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/h264enc.cc) is an element derived from `GstVideoEncoder`.

```mermaid
flowchart LR
  U["Upstream thread<br>Sends frames"] -- "physical address of the frame" --> E["Hardware encoder<br>At most 4 frames in the encoder"]
  E -- "H.264 data" --> R["Receiving thread<br>Matches the data to the original frame by timestamp"]
  R --> D["Downstream"]
  R -- "signals a free slot" --> U
```

- **When the input format is set**, the element creates the encoder channel. It uses the High profile and a constant bitrate (CBR). For the level, it selects the lowest one that fits the resolution and the frame rate. For the channel number, it uses a free one.
- **Sending** ([HandleFrame()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/h264enc.cc#L349)): The encoder processes several frames at the same time. The element keeps at most 4 frames in the encoder and, when no slot is free, waits until one becomes free. If no slot is free after 2 seconds of waiting, it reports an error.
- **Receiving** ([Receive()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/h264enc.cc#L166)): A dedicated thread gets the encoded data and passes it downstream. The data is small, so the thread copies it into an ordinary buffer.
- **Matching input and output**: The element puts a timestamp on the frame when it sends it, and matches the output data to the original frame by this timestamp. It does not match by counting frames, because the encoder sometimes drops a frame. For a dropped frame, it logs a warning and finishes the frame without output.
- **Frame lifetime**: GStreamer holds the input frame until its encoding is finished. Until then, the frame does not return to the camera.
- **Keyframe requests**: The element passes a request from downstream to the encoder unchanged. WebRTC uses this when a new browser connects.

### Frames made by other elements

When the input is not Axera memory (when `ax::GetPicture()` returns a null pointer), the element copies the frame into a pool of 6 frames allocated for the encoder and then sends it ([SendCopy()](https://github.com/owhinata/llm630/blob/6848d7b22a5ef6ac91f1debbe7335fe1b392810f/rootfs/gst_axera/src/h264enc.cc#L323)). Ordinary elements such as `videotestsrc` can therefore be connected, too.

A frame passed to the encoder must be in a block of an SDK pool. When memory allocated with a different SDK function is passed, the send function succeeds, but no data comes out (verified on the board).

With `GST_DEBUG=axh264enc:6`, the log shows `copied` for the frames that were copied.

## Flicker suppression (banding from lamps)

Under lamps that blink, horizontal bands (flicker) appear in the frame unless the exposure time is a multiple of the blinking period. The code that opens the camera ([camera.cc](https://github.com/owhinata/llm630/blob/787183788ec3fea89220798f775ba91c1a890dce/apps/camera_detect/src/camera.cc#L219)) sets the SDK's automatic exposure as follows.

- It keeps the exposure time at a multiple of the period (10 ms for 50 Hz mains, 8.3 ms for 60 Hz). Gain makes up for the missing brightness. The SDK's default settings do this only at the shortest exposure time.
- It checks the brightness every 15 frames. When the frame is more than 2.5 times brighter than the target even at an exposure of 10 ms, it allows shorter exposure times, because a frame with flicker is better than an overexposed frame. When the exposure time becomes longer than 6 ms, it restores the original setting.

Measured on 2026-12-20 with a light that blinked at 298 Hz. Before the fix, the bands had 1.9 % of the brightness at an exposure time of 8.4 ms. After the fix, they had 0.05 to 0.2 %. The source of this light was not identified.

## Measurement results

Measured on 2026-12-20 in a dark room.

| Item | Result |
|---|---|
| From the camera to the encoder, 600 frames in 4K | 0 copies, 0 dropped frames |
| Time elapsed since capture when the frame reached the element | 24 to 28 ms |
| CPU usage of the process | 18 % of one CPU |
| Encoding while drawing into 4K, 300 frames | 29.1 fps |

Some runs of the measurement with drawing had 22 to 28 fps. This was not separated from the effect of the camera's frame rate dropping in the dark.

## Implementation findings

- **A no-share flag causes more copies.** With `GST_MEMORY_FLAG_NO_SHARE` set on the memory, the 4K frame was copied even when a buffer was duplicated only to change its timestamp. Implementing the `Share()` function above fixed this.
- **The sensor library does not declare its dependency.** `libsns_sc850sl.so` uses functions of `libax_sys.so` but does not declare it as a dependency. To use the sensor library from a plugin, the code first reopens `libax_sys.so` so that other libraries can resolve its symbols (`RTLD_GLOBAL`).
- **A buffer received from appsink was not writable in the environments that we measured.** These are the board (GStreamer 1.26.2, 2026-12-20) and a computer (GStreamer 1.24.2, 2026-12-23). The reason is that appsink holds a reference to the buffer as well, and this was the same with `enable-last-sample=false`. `gst_buffer_make_writable()` duplicates only the buffer structure, so mapping the frame for writing with `gst_video_frame_map()` after that copies the frame. Mapping the memory of the buffer directly does not copy it. However, write through a direct map only when nothing else, such as another branch of a `tee`, uses the same frame ([GStreamer elements](../development/gstreamer.md)).
- **When appsink and appsrc are in one pipeline, set `async=false` on the sink elements.** Without it, the pipeline stays in preroll at start (the state in which a sink element waits for its first buffer) and does not proceed.
- **The caps of appsrc need `interlace-mode=progressive`.** The input caps of `axh264enc` require it.
- **An SDK function returns an error when a signal interrupts it.** `camera_detect` blocks the termination signals (`SIGINT`, `SIGTERM`) and checks for them in its loop.
- **When idle, the encoder checks for the next frame every 20 ms.** Sending one frame at a time and waiting for the result took about 24 ms per frame (measured on the board).

## Unverified items

- When frames are sent to the encoder much faster than 30 fps, 1 to 2 frames are occasionally lost without notice. The cause is unknown. It has not happened with the camera input at 30 fps.
- The cause of the runs in which the frame rate of encoding while drawing dropped to 22 to 28 fps was not isolated.
- The behaviour when downstream of `axcamerasrc` keeps holding more than 6 frames is untested.
- Elements for H.265 and JPEG are not implemented. The hardware encoders work when they are used directly from the SDK ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)).
