# Linux 6.18 for the LLM630 Compute Kit

```bash
kernel/build.sh        # once: compiler, build container and signing tools
kernel/6.18/build.sh   # results in kernel/out/6.18
```

**Boots from slot B (tested 2026-12-19).** eMMC, USB (adb), Wi-Fi, I2C, the temperature sensor and
both CPUs work, and the watchdog returns the board to slot A. Bluetooth is detected but was not
used. Ethernet was not tested with a cable. The vendor's `.ko` files are for 4.19 and do not load
here. Their drivers for the camera, the ISP, the NPU and the video and JPEG encoders run when they are
[linked again](#axeras-drivers). The video decoder and the display are not done yet.

| File | Contents |
|---|---|
| `versions.env` | Pinned sources: [onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e) (6.18.57 for the AX630C NanoKVM Pro) and ESP-Hosted-NG |
| `m5stack-llm630-compute-kit.dts` | This board: memory layout, eMMC and SDIO timing, Ethernet, I2C, LEDs |
| `llm630.config` | Options on top of `ax630c_nanokvm_pro_defconfig` |
| `esp_hosted_ng/`, `patches/` | The ESP32-C6 Wi-Fi/Bluetooth driver, built in |
| `axera_osal/` | Our OSAL (the layer between Axera's drivers and the kernel) and the script that adapts their objects |
| `onekvm_osdrv/` | No longer used with the current device tree. Open NPU and camera input drivers from [onekvm/osdrv-ax620e](https://github.com/onekvm/osdrv-ax620e), patches for RAW10 sensors, and an SC850SL driver; all modules |

## Differences from the stock kernel that matter in tests

- The command line is built in, because U-Boot's stored one hides the console.
- The root file system is mounted read-only.
- The watchdog resets the board about 5 minutes after the start unless something opens
  `/dev/watchdog`. After a reset from slot B, the board starts slot A.
- There is no `/dev/mem` until `ax_osal` is loaded: the board's start scripts write to registers
  whose clocks may be off.
- The console log is kept in the same memory as the stock kernel's (`ramoops`), so it can be
  read in `/sys/fs/pstore` or `/var/lib/systemd/pstore` after returning to slot A.
- The Wi-Fi driver must have the version of the ESP32-C6's firmware (NG-1.0.3.0.2).

## Axera's drivers

**Work (tested 2026-12-19):** the SC850SL gives 3840x2160 NV12 pictures from the hardware ISP at
30 fps, with automatic exposure and white balance. YOLO11n on the NPU gives the same output, byte for
byte, as the stock kernel. Scaling, colour conversion and JPEG run in hardware, too:
[camera_detect](../../apps/camera_detect/README.md) uses all of them. The camera's 4K picture was also
encoded as H.264 and H.265 at 30 fps.

Put `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` in `kernel/dl/`; `build.sh axera` takes the
objects of the drivers from it. They may not be redistributed, and neither may the modules.
The modules are not loaded at boot. Load them in this order:

```bash
# Kernels built before CONFIG_AXERA_VPU was turned off: take the encoders from its driver.
for d in 4010000.venc 4000000.jenc; do
    echo $d > /sys/bus/platform/drivers/axera-vpu/unbind
    echo ax_${d#*.} > /sys/bus/platform/devices/$d/driver_override
done
insmod ax_osal.ko
insmod ax_sys.ko
insmod ax_cmm.ko args="cmmpool=anonymous,0,0xA0000000,2560M"
for m in ax_pool ax_base ax_npu ax_ivps ax_vpp ax_gdc ax_tdp ax_mipi_rx ax_proton \
         ax_venc ax_jenc; do
    insmod $m.ko
done
```

- Programs need the libraries of the same SDK. Those on the board (`/opt/lib`) are older and must
  not be mixed with them.
- As on the stock kernel, Linux has 1.5 GiB of memory and the drivers have the other 2.5 GiB.
- `ax_osal`'s parameter `log_level` (3 to 7) sets how much the drivers write to the log.
- The modules cannot be unloaded.

## The open drivers

These were used before, with an older device tree (commit `e76f79e`). [npu_llm](../../apps/npu_llm/README.md)
still needs them and does not run with the current one.

### NPU

**Works (tested 2026-12-19):** YOLO11n and MobileNetV2 give the same output, byte for byte, as the
stock kernel, at the same speed. Qwen2.5 0.5B runs with [npu_llm](../../apps/npu_llm/README.md).
The module `onekvm_ax630c_npu` is not loaded at boot. It creates `/dev/onekvm-ax-npu`, which is not
compatible with Axera's libraries; other models need the runtime of [onekvm/onekvm-npu](https://github.com/onekvm/onekvm-npu).

Linux had 3 GiB of memory, of which 1 GiB (0xc0000000) was the pool for NPU buffers.

### Camera

**Works (tested 2026-12-19):** M5Stack's CamModule SC850SL gives 3840x2160 raw frames at 30 fps; 900
frames came without a loss. Exposure, gain and the test pattern work. There is no open ISP driver, so the
frames are raw Bayer data: no colour conversion, no automatic exposure or white balance.
An older version of camera_detect (commit `e76f79e`) did these on the CPU.

Load the modules in this order; they are not loaded at boot:

```bash
for m in mc videodev v4l2-async v4l2-fwnode regmap-i2c v4l2-cci videobuf2-common \
         videobuf2-memops videobuf2-v4l2 sc850sl open_vin_csi2 open_vin_capture; do
    insmod $m.ko
done
dd if=/dev/video0 of=frame.raw bs=10368000 count=1 iflag=fullblock
```

- A frame is 10,368,000 bytes: BGGR, 10 bits per pixel, packed without gaps from the lowest bit
  (four pixels in five bytes). V4L2 has no name for this; the driver calls it `BGAL`.
- `read()` copies slowly (about 9 fps). Use `mmap` for 30 fps.
- The controls are on the sensor's `/dev/v4l-subdev*`.
- "link not locked after start" in the log has no effect on the frames.
