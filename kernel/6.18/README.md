# Linux 6.18 for the LLM630 Compute Kit

```bash
kernel/6.18/build.sh       # builds in Docker; results in build/kernel-6.18
./install.sh kernel 6.18   # replaces the kernel of the installed Debian
./install.sh kernel 7.3    # and back
```

The kernel of this system until 2026-12-24. Since then `install.sh install`, the root file system and the apps
take their files from [Linux 7.3](../7.3/README.md), whose page has only what differs: what this page says
holds for both kernels unless it names a version. `build.sh` needs Axera's SDK in `kernel/6.18/dl/`.

The compiler is Arm's GCC 14.2. With it, Debian, Wi-Fi, microSD, camera_detect with
its H.264 view, 4K H.264 with GStreamer and npu_llm were tested on 2026-12-20; the other results below are
from kernels built by GCC 10.3 and 11.3.

**Runs in slot A with our Debian, and the stock kernel is in slot B (tested 2026-12-20);** see
[Boot slots](../../rootfs/README.md#boot-slots). eMMC, microSD, USB (adb), Wi-Fi, I2C, the temperature
sensor and both CPUs work. Bluetooth is detected but was not
used. Ethernet was not tested with a cable. The vendor's `.ko` files are for 4.19 and do not load
here. Their drivers for the camera, the ISP, the NPU and the video and JPEG encoders run when they are
[linked again](#axeras-drivers). The display is not done yet.

| File | Contents |
|---|---|
| `versions.env` | Pinned sources: kernel.org's stable 6.18 (6.18.70), the changes of [onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e) for the AX630C NanoKVM Pro (their tree is 6.18.57 with them) on top, and ESP-Hosted-NG |
| `m5stack-llm630-compute-kit.dts` | This board: memory layout, eMMC, microSD and SDIO timing, Ethernet, I2C, LEDs |
| `llm630.config` | Options on top of `ax630c_nanokvm_pro_defconfig` |
| `initramfs/` | The first program, which starts Debian or the stock system |
| `esp_hosted_ng/` | Build files of the ESP32-C6 Wi-Fi/Bluetooth driver, built in |
| `patches/` | Changes to that driver and to the microSD card's driver |
| `axera_osal/` | Our OSAL (the layer between Axera's drivers and the kernel) and the script that adapts their objects |

## Differences from the stock kernel that matter in tests

- The command line is built in, because U-Boot's stored one hides the console.
- A small program in the kernel, `initramfs/init.c`, chooses the root file system: our
  [Debian](../../rootfs/README.md) in `/debian13` of the rootfs partition, writable, or, when there is no
  `/debian13/usr/lib/systemd/systemd`, the stock system, read-only.
- The watchdog resets the board about 5 minutes after the start unless something opens
  `/dev/watchdog`. Debian does. After a reset, the [boot slots](../../rootfs/README.md#boot-slots) decide
  which kernel starts.
- There is no `/dev/mem` until `ax_osal` is loaded: the board's start scripts write to registers
  whose clocks may be off.
- The console log is kept in the same memory as the stock kernel's (`ramoops`), so it can be
  read in `/sys/fs/pstore` or `/var/lib/systemd/pstore` after starting the other kernel.
- The Wi-Fi driver must have the version of the ESP32-C6's firmware (NG-1.0.3.0.2).

## Axera's drivers

**Work (tested 2026-12-19):** the SC850SL gives 3840x2160 NV12 pictures from the hardware ISP at
30 fps, with automatic exposure and white balance. YOLO11n on the NPU gives the same output, byte for
byte, as the stock kernel. Scaling, colour conversion and JPEG run in hardware, too:
[camera_detect](../../apps/camera_detect/README.md) uses all of them. The camera's 4K picture was also
encoded as H.264 and H.265 at 30 fps.

Put `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` in `kernel/6.18/dl/`; `build.sh axera` takes the
objects of the drivers from it. They may not be redistributed, and neither may the modules.
[Our Debian](../../rootfs/README.md) has all of them:

| Modules | |
|---|---|
| `ax_osal`, `ax_sys`, `ax_cmm`, `ax_pool`, `ax_base`, `ax_npu`, `ax_ivps`, `ax_vpp`, `ax_gdc`, `ax_tdp`, `ax_mipi_rx`, `ax_proton`, `ax_venc`, `ax_jenc` | Loaded at boot, in this order |
| `ax_vdec` (video decoder), `ax_ive` (picture analysis), `ax_avs` (stitching of several cameras), `ax_audio` | Load without errors and make their devices (2026-12-20); not used yet. `sudo modprobe NAME` |
| `ax_vo` (display), `ax_vfb` (`ax_fb` in the SDK), `ax_mipi_switch`, `ax_ddr_dfs` (memory clock) | Load, but find no device: our device tree has none for them |

`ax_vo` and `ax_vfb` get no `/dev/dri` or `/dev/fb*`, because Axera's DRM driver is only in their 4.19 kernel.
`ax_perf_monitor` is missing: the SDK has only the finished 4.19 module of it.

- Programs need the libraries of the same SDK. Those on the board (`/opt/lib`) are older and must
  not be mixed with them.
- As on the stock kernel, Linux has 1.5 GiB of memory and the drivers have the other 2.5 GiB.
- `/proc/ax_proc/logctl` sets how much the drivers (`klog`) and Axera's libraries (`ulog`) write, as on the
  stock kernel: `cat` shows it, `echo klog all 3 > /proc/ax_proc/logctl` leaves only errors of the drivers. The
  libraries' messages go to the journal (`journalctl _COMM=PROGRAM`); `echo ulog console > /proc/ax_proc/logctl`
  shows them in the terminal. The first program after a start reads
  [`/etc/ax_syslog.conf`](../../rootfs/files/etc/ax_syslog.conf). Until then, `ax_osal`'s parameter `log_level`
  (3 to 7) applies.
- `ax_osal` does not stop the clock of a device while an interrupt of the device is pending
  (`axera_osal/osal_clk.c`, the same file as in [`kernel/7.3`](../7.3/README.md), where a start failed without
  it). The kernel of 6.18 does not count preemption (`PREEMPT_NONE`), so the OSAL cannot tell a caller that
  holds a spinlock from one that may sleep. Every caller leaves the check of the interrupts and the stop to a
  work. Measured on 6.18.70 (2026-12-24): `clk_atomic_stops` counted 2 stops in a start and one for each of
  120 frames of H.264; the work found the interrupt of `ax_venc` still pending in 2 of 5 runs that loaded the
  module while CPU0 wrote lines of 400 characters to the serial console, and stopped the clock 65 ms later;
  in normal starts it did not. With the code before it, in which the caller waited, the stop had to wait in
  2 of 3 such runs (2026-12-23). Each run began with a restart that left `ax_venc` and `ax_jenc` out
  (`blacklist` in a `.conf` file in `/etc/modprobe.d/`), and with the counters at 0.
- The modules cannot be unloaded.
- Use modules and kernel of the same build. The kernel does not notice a difference.

## Older versions

Up to commit `594c740` this directory also had open NPU and camera drivers from
[onekvm/osdrv-ax620e](https://github.com/onekvm/osdrv-ax620e). They worked with the device tree of commit `e76f79e`.
