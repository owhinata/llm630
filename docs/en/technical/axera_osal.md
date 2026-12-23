# Using Axera's drivers on Linux 6.18 (OSAL)

Axera developed the drivers for the camera (ISP), the NPU and the encoders for Linux 4.19, and their source is not public. This repository relinks the driver objects included in Axera's SDK for Linux 6.18 through a custom OS abstraction layer (OSAL). With this method, the 4K camera, the NPU and the H.264 encoder produced the same results as on the stock kernel (verified on 2026-12-19).

## The problem

- The drivers installed on the board (`ax_*.ko`) are built for Linux 4.19.125 only. They do not load on 6.18.
- The source of the drivers is not public.
- The image quality calculations, auto exposure and white balance are in the SDK's libraries (user space). However, the ISP register settings and the interrupt handling are in the drivers, so the libraries do not work on their own.

The SDK (V3.0.0_C3), however, includes the driver objects (`.o`) from before they are linked into the kernel. The drivers call most kernel functions through a thin layer called **OSAL** (OS abstraction layer). Therefore, if an OSAL is implemented for 6.18 and the objects are relinked, the drivers themselves can be used unchanged.

## Approach: the official SDK and a custom OSAL

Open-source drivers also exist for the NPU, the camera and the encoders ([onekvm/osdrv-ax620e](https://github.com/onekvm/osdrv-ax620e) and others). This repository also used the open-source drivers for the NPU and the camera up to commit `594c740`. On 2026-12-19, it switched to relinking Axera's drivers.

| Item | Open-source drivers | Axera's drivers + custom OSAL |
|---|---|---|
| ISP (color, exposure, noise) | No driver. The CPU does the color conversion and the auto exposure | The hardware ISP can be used |
| SDK libraries | Cannot be used. A dedicated runtime is required | The same API as on the stock system can be used unchanged |
| CPU usage of the program that captures the camera video (4K, 30 fps) | About 0.9 cores in total | About 0.19 cores |
| Driver source | Available | Not available (only the OSAL and the conversion script are our own) |

- The CPU usage values were measured on 2026-12-19. Each is a single reading of `top`.
- The kernel itself is still kernel.org's 6.18 with onekvm's changes for the AX630C applied ([The Linux 6.18 kernel](kernel_6.18.md)). Only the open-source drivers for the NPU, the camera and the encoders are no longer used.

## How it works

```mermaid
flowchart TB
  APP["Apps, GStreamer elements"]
  LIB["Axera SDK V3 libraries<br>/opt/axera/lib"]
  KO["ax_*.ko<br>Converted objects of Axera's drivers and<br>the glue code that prepare.py generates"]
  OSAL["ax_osal.ko<br>Custom OSAL"]
  K["Linux 6.18"]
  HW["AX630C: ISP, NPU, encoders"]
  APP --> LIB
  LIB -- "ioctl, mmap" --> KO
  KO -- "OSAL functions" --> OSAL
  KO -- "unchanged functions are called directly" --> K
  OSAL --> K
  K --> HW
```

We wrote the following two components in `kernel/6.18/axera_osal/`. We did not use Axera's source.

- **OSAL** (`osal_*.c`): implements the functions that the drivers call, using the functions of the 6.18 kernel. It is built as `ax_osal.ko`.
- **Conversion script** ([prepare.py](https://github.com/owhinata/llm630/blob/2764fd0edf1d8f54da2e61fc700caf4f9907b6d9/kernel/6.18/axera_osal/prepare.py)): converts the SDK's objects into objects that can be linked into 6.18 modules.

The default kernel is Linux 7.3 (since 2026-12-24). The `ax_osal.ko` and `ax_*.ko` installed in Debian are the ones that `kernel/7.3/build.sh` builds from `kernel/7.3/axera_osal/`. This page describes the OSAL for 6.18. The OSAL for 7.3 is the one for 6.18 with added compatibility functions for the semaphore structure and the platform driver registration, both of which changed in 7.3. The clock functions (`osal_clk.c`) are the same file as for 6.18 ([The Linux 7.3 kernel](kernel_7.3.md#axeras-drivers)).

### What the OSAL provides

| File | What it provides |
|---|---|
| `osal_sync.c` | Locks, semaphores, wait queues, workqueues, timers, threads |
| `osal_dev.c` | Device files, platform devices, resets, interrupts, memory allocation and mapping, I2C, the entries of `/proc/ax_proc`, frequency scaling (devfreq) |
| `osal_clk.c` | Clocks. Before a clock stops, it waits until the interrupts of the device have been handled |
| `osal_lib.c` | String and division functions. Replacements for functions that exist in 4.19 and whose interface changed in 6.18 |
| `osal_file.c` | Device files for the video and JPEG encoders. These two drivers access the layout of 4.19 structures directly |
| `osal_log.c` | `/proc/ax_proc/logctl`, which controls the log output |

The OSAL also creates the devices that exist in Axera's kernel itself but not in 6.18.

- `/dev/ax_os_mem`: used by the libraries' memory allocation. Without this device, the allocation fails.
- `/dev/ax_hrtimer`: used by the libraries' short sleeps. Without this device, the libraries do not sleep and busy-loop instead.
- `/dev/mem`: used by the libraries to map registers and buffers. The 6.18 kernel is built with `/dev/mem` disabled, so this device is created only when `ax_osal` is loaded.

The data structures that the objects and the OSAL share are defined in [ax_osal.h](https://github.com/owhinata/llm630/blob/528092698774ce892c6c54ff96a8bbcb22518878/kernel/6.18/axera_osal/ax_osal.h). The objects were built against these definitions, so the definitions cannot be changed.

### Waiting for interrupts before a clock stops

At the end of its probe, `ax_venc` starts a command and stops the clock of the encoder about 0.3 ms later, without waiting for the interrupt. If the CPU that takes the interrupt cannot handle it in that time, the interrupt cannot be cleared through the registers whose clock has stopped, and the handler is called repeatedly without end. On 2026-12-23, the first boot of Linux 7.3.10 failed in this way.

Before the clock functions of the OSAL (`osal_clk.c`) stop a clock, they wait until the interrupts of the device have been handled. They do not stop the clock while an interrupt is pending ([AX_OSAL_DEV_clk_disable_unprepare()](https://github.com/owhinata/llm630/blob/376757c600bda3537b22f56c1c6d9f76a77506c6/kernel/6.18/axera_osal/osal_clk.c#L341-L386)). This file was written for 7.3, and the same file was added to the OSAL for 6.18. For the details of the behavior, the values measured with 7.3.10 and the test on the PC, see [The Linux 7.3 kernel](kernel_7.3.md#waiting-for-interrupts-before-a-clock-stops).

With the configuration of the 6.18 kernel (`PREEMPT_NONE`), the kernel does not count preemption (`CONFIG_PREEMPT_COUNT` disabled). In this configuration, the OSAL cannot detect a caller that holds a spinlock with interrupts enabled. On 6.18, the caller therefore neither checks the interrupts nor stops the clock, and passes the stop to the work. The work stops the clock if no interrupt is pending, and checks every 20 ms if one is pending.

The reproduction of the race and the test of the deferred stop were carried out with the following steps. In both tables below, the rows "Reproduction of the race" and "Deferred clock stop" are results of these steps. The row "Boot, app tests, H.264 encoding" is the result after a normal boot, which loads the 14 modules of the boot, and does not use these steps.

1. Put a temporary configuration file with the 2 lines `blacklist ax_venc` and `blacklist ax_jenc` in `/etc/modprobe.d/` (the tests used `/etc/modprobe.d/llm630-test-venc.conf`). `modprobe` reads only files whose names end in `.conf`. `ax_jenc` depends on `ax_venc`, so both are specified.
2. Reboot. The modules cannot be unloaded, so the board was rebooted before every load.
3. Before the load, check that `/proc/interrupts` has no line for `ax_venc` and that the 3 counters are 0. This was the state in every run.
4. Run `modprobe ax_venc` while kernel messages are written under the conditions of the table. The counter values in the rows "Reproduction of the race" and "Deferred clock stop" are changes relative to the 0 checked in step 3.
5. After all tests, delete the configuration file and reboot.

The results with this implementation are as follows (2026-12-24, 6.18.70).

| Item | Result |
|---|---|
| Boot, app tests, H.264 encoding | Debian started and loaded the 14 modules of the boot. After the boot, `clk_atomic_stops` was 2, and `clk_irq_waits` and `clk_late_stops` were 0. All tests of camera_detect, webrtc_detect, npu_llm (3 each) and onnxruntime_benchmark (7) passed. While 120 frames were encoded as H.264, the interrupt count of `ax_venc` increased by 120, and `clk_atomic_stops` increased from 2 to 122. `clk_late_stops` stayed 0. After the encoding, the clock of the encoder was stopped (verified with the value of the clock control register) |
| Reproduction of the race | `ax_venc` was loaded on CPU1 while CPU0 was writing 400-character lines to the serial console (115200 bps; 5 runs, with a reboot before each). In 2 of 5 runs, `clk_late_stops` increased from 0 to 1 (an interrupt was pending at the first check of the work, and the work stopped the clock after the interrupt had been handled. In the kernel log, the completion of the stop was written 65 ms after the warning about the deferred stop). In all 5 runs, `clk_atomic_stops` increased from 0 to 1 and `clk_irq_waits` stayed 0. The interrupt occurred only once in every run |
| Deferred clock stop | After a reboot with the same steps, `ax_venc` was loaded while 280-character lines were written at 9600 bps (the task that writes the lines ran with `SCHED_FIFO`, 1 run). `clk_late_stops` and `clk_atomic_stops` increased from 0 to 1, and the completion of the stop was written 639 ms after the warning about the deferred stop. The clock of the encoder kept running until the interrupt had been handled (verified with the value of the clock control register). The interrupt occurred only once |

The following table shows the results with the implementation before this change ([2764fd0](https://github.com/owhinata/llm630/blob/2764fd0edf1d8f54da2e61fc700caf4f9907b6d9/kernel/6.18/axera_osal/osal_clk.c#L289-L331)), in which the caller waits for the interrupts in place (2026-12-23, 6.18.70). In that implementation, a caller judged as able to sleep waited for the interrupts in place.

| Item | Result |
|---|---|
| Boot, app tests, H.264 encoding | Debian started and loaded the 14 modules of the boot. All tests of camera_detect, webrtc_detect, npu_llm (3 each) and onnxruntime_benchmark (7) passed. While 120 frames were encoded as H.264, the interrupt count of `ax_venc` increased by 120. `clk_irq_waits`, `clk_late_stops` and `clk_atomic_stops` stayed 0 throughout |
| Reproduction of the race | `ax_venc` was loaded on CPU1 while CPU0 was writing 400-character lines to the serial console (115200 bps; with a reboot before each run). In 2 of 3 runs, `clk_irq_waits` increased from 0 to 1 (an interrupt was pending when the clock was to stop, and the OSAL waited until it was handled). In 2 runs with 80-character lines, no wait occurred (`clk_irq_waits` stayed 0). The interrupt occurred only once in every run |
| Deferred clock stop | After a reboot with the same steps, `ax_venc` was loaded while 280-character lines were written at 9600 bps. In 1 run with a higher priority (`SCHED_FIFO`) of the task that writes the lines, `clk_late_stops` increased from 0 to 1, and the clock stopped after the interrupt had been handled. In 1 run without the higher priority, `clk_irq_waits` stayed 0. The interrupt occurred only once in both runs |

6.18 and 7.3 differ in the following 2 points.

- On 6.18, the task that writes a kernel message also sends it to the serial console. On 7.3, a dedicated thread sends it. The procedure of the reproduction therefore differs.
- On 6.18, the work carries out every stop (see above). `clk_atomic_stops` increases on every stop. `clk_irq_waits` increases only for the wait when the device is released. On 7.3, a caller that can sleep waits for the interrupts in place. In the implementation before this change, a caller that did not have interrupts disabled waited for the interrupts in place on 6.18 as well (the second table above).

### Converting the objects for 6.18

The objects were built to be linked into a 4.19 kernel. For each driver, `prepare.py` does the following.

1. It removes the tables whose format is specific to 4.19 (the table of initialization functions, the table of exported symbols and so on).
2. It makes the initialization function and the exported symbols available to a small generated C file (the glue code). The glue code also passes on the module parameters.
3. It redirects calls to functions whose interface changed between 4.19 and 6.18 to the OSAL's `ax_compat_*` functions.
4. It rewrites machine code that depends on the layout of 4.19 structures. The targets are the instructions that read `pid`, `tgid`, `preempt_count` and so on of the running task. In SDK V3.0.0_C3, there were 24 such places in total across 21 drivers.
5. If it finds an instruction or a table in an unexpected format, it aborts the conversion. This prevents it from generating a wrong module without an error.

The offsets of `pid` and the other fields in the 6.18 kernel are obtained by compiling [offsets.c](https://github.com/owhinata/llm630/blob/7a60c44b607850e75e148e38848d8dd2788e0148/kernel/6.18/axera_osal/offsets.c) against that kernel. When the kernel configuration changes, the offsets still match automatically.

## Building and loading

```mermaid
flowchart LR
  SDK["Axera SDK V3.0.0_C3<br>Driver objects<br>for 4.19.125"] --> P["prepare.py<br>Removes tables, rewrites instructions<br>renames symbols"]
  OFF["offsets.c<br>Offsets in 6.18"] --> P
  P -- "converted objects, glue code" --> KB["Built as<br>6.18 modules"]
  SRC["osal_*.c<br>Custom OSAL"] --> KB
  KB --> M["ax_osal.ko and ax_*.ko<br>Installed in Debian"]
```

The diagram is for 6.18. The modules for 7.3 are built in the same way from the files in `kernel/7.3/axera_osal/`.

```bash
kernel/7.3/build.sh           # the default, 7.3: build everything, including the kernel
kernel/7.3/build.sh axera     # the default, 7.3: rebuild only the drivers
kernel/6.18/build.sh          # 6.18: build everything, including the kernel
kernel/6.18/build.sh axera    # 6.18: rebuild only the drivers
```

The SDK's files may not be redistributed. Each user obtains them and places them in `kernel/7.3/dl/`. To build 6.18, place them in `kernel/6.18/dl/` as well ([Build and install](../setup/getting_started.md)). The built modules may not be redistributed either.

At boot, Debian loads the following 14 modules in this order ([axera.conf](https://github.com/owhinata/llm630/blob/4b595862fa4e460ab3724305b320ac6eacd7c754/rootfs/files/etc/modules-load.d/axera.conf)).

| Module | Role |
|---|---|
| `ax_osal` | Custom OSAL |
| `ax_sys`, `ax_cmm`, `ax_pool`, `ax_base` | Common parts and memory for video |
| `ax_npu` | NPU |
| `ax_ivps`, `ax_vpp`, `ax_gdc`, `ax_tdp` | Scaling, color conversion, drawing |
| `ax_mipi_rx`, `ax_proton` | Camera receiver and ISP |
| `ax_venc`, `ax_jenc` | Video and JPEG encoders |

The memory split is the same as on the stock kernel. Linux uses 1.5 GiB, and the drivers use the remaining 2.5 GiB (from 0xA0000000) for video and models.

The state of the other modules is as follows (verified on 2026-12-20).

| Module | State |
|---|---|
| `ax_vdec`, `ax_ive`, `ax_avs`, `ax_audio` | Load without errors and create their devices. Their functions are untested. Load them with `sudo modprobe NAME` |
| `ax_vo`, `ax_vfb`, `ax_mipi_switch`, `ax_ddr_dfs` | Load, but do not work because the device tree has no matching nodes |
| `ax_perf_monitor` | Cannot be built. The SDK includes only a prebuilt module for 4.19 |

## Supported and tested features

Measured on 2026-12-19 with the 6.18.57 kernel. After the kernel was updated to 6.18.70, the camera, the NPU and the encoders still work (verified on 2026-12-22).

| Item | Result |
|---|---|
| Loading the modules | `ax_osal` and Axera's 13 modules loaded without errors |
| Camera (SC850SL, 3840 × 2160, NV12) | 900 frames with no dropped frames, 29.98 fps. The ISP processing time was 22.7 ms |
| ISP test image (2688 × 1520) | The processing time was 11.5 ms, the same as on the stock kernel |
| Auto exposure, white balance | Natural brightness and color indoors |
| NPU (YOLO11n) | The NPU inference time was 1.56 to 1.68 ms on average. With 3 inputs, all 9 outputs were exactly identical to those on the stock kernel |
| NPU (Qwen2.5 0.5B) | 270 tokens were identical to the result on the stock kernel. The generation speed was also the same ([npu_llm](../development/npu_llm.md)) |
| Camera → scaling → NPU → JPEG → browser | 195 seconds, 5,828 frames with no dropped frames, 29.9 fps |
| Repeated scaling (VPP) | 45,006 times without the camera and 3,884 times in 4K with the camera, with no failures |
| H.264, H.265 (4K from the camera) | Both 29.7 fps with no dropped frames. The longest run was 80 seconds, 2,400 frames |
| Continuous operation (2026-12-21) | Camera, NPU, H.264 and sending over WebRTC for about 15.5 minutes. It kept 30 fps; 28,003 frames were detected and 7 frames were dropped (counted by the app) |

During long runs, a rising temperature can throttle the frequencies, and the frame rate can drop ([Thermal throttling](thermal.md)).

## Use without root privileges

Users in the group `axera` can use the camera, the NPU and the encoders without being root. The Debian user `debian` belongs to this group.

- A udev rule ([60-axera.rules](https://github.com/owhinata/llm630/blob/25b60ea59b99c1c86ab706c6862d9c03cbccc796/rootfs/files/etc/udev/rules.d/60-axera.rules)) sets the group of the device files to `axera`.
- Some of Axera's drivers check for root privileges when a device is opened. In place of this check, the OSAL controls access through the permissions of the device files.
- At the same time, the OSAL restricts the physical memory that a non-root program can map through `/dev/mem` and the drivers to the ranges that the SDK uses ([ax_mem_allowed()](https://github.com/owhinata/llm630/blob/2764fd0edf1d8f54da2e61fc700caf4f9907b6d9/kernel/6.18/axera_osal/osal_dev.c#L222)). The ranges are the 2.5 GiB for the drivers, 2 pages of registers, and the pages of `/dev/ax_os_mem` and `logctl`. Kernel memory cannot be mapped.
- The camera, the NPU and H.264 used only these ranges (verified on 2026-12-20).

!!! warning "Add only trusted users to the group axera"
    The physical addresses passed to the drivers' ioctls are not restricted. Assume that users in the group `axera` can read and write memory through the hardware.

## Logs

On the stock kernel, `/proc/ax_proc/logctl` controls the log output of the drivers and the libraries. The OSAL provides the same interface (`osal_log.c`).

```bash
cat /proc/ax_proc/logctl                  # show the current settings
echo klog all 3 > /proc/ax_proc/logctl    # log only errors from the drivers
echo ulog console > /proc/ax_proc/logctl  # print the libraries' messages to the terminal
```

- The first program that runs after boot loads the settings in [/etc/ax_syslog.conf](https://github.com/owhinata/llm630/blob/df5ddaf1f077ce389949ca715c49e547ccc91838/rootfs/files/etc/ax_syslog.conf). Until then, the value of `ax_osal`'s module parameter `log_level` (3 to 7) applies.
- The libraries' messages are recorded in the journal (`journalctl _COMM=PROGRAM`). `/dev/ax_log`, which Axera's syslog receives on the stock system, is connected to journald on Debian.
- The libraries print about 90 lines of errors and warnings every time a program starts. They do not affect operation, so they are not shown in the terminal.

## Features of 4.19 that 6.18 lacks

Axera's 4.19 kernel has Axera-specific features. Of these, 6.18 lacks the following (verified on 2026-12-21 against the devices that the libraries use).

| Missing feature | Effect |
|---|---|
| Display (Axera's DRM driver) | Even with `ax_vo` and `ax_vfb` loaded, nothing is displayed on the screen |
| Power management such as sleep | The libraries log that the initialization of power management failed. We assume that this has no effect as long as sleep is not used (a guess) |
| Axera's own encryption API (`/dev/ax_cipher`) | The SDK's encryption library cannot be used |
| NPU bandwidth limiting, DDR frequency scaling, the auxiliary RISC-V core | Not used |
| PWM, ADC, RTC, audio | Not enabled |

Only the NPU has a frequency scaling (devfreq) device. Its governor is `performance`, and the OSAL returns no load figures. The frequency is therefore not adjusted to the load. The only thing that lowers the NPU frequency is the throttling that the kernel applies when the temperature rises ([Thermal throttling](thermal.md)). Blocks such as scaling and the encoders run at the frequency that was set initially.

## Limitations

- The modules cannot be unloaded. To replace them, reboot.
- Use modules and a kernel from the same build. If the builds differ, the kernel does not detect the mismatch.
- Programs need the libraries of the same SDK (V3). The libraries in `/opt/lib` of the stock system are an older version (V2), and programs do not work when V2 and V3 are mixed. On Debian, the libraries are in `/opt/axera/lib`.
- Only one program at a time can use the camera and the NPU.
- When frames are fed to the H.264 encoder much faster than 30 fps, 1 to 2 frames are occasionally lost without notification (observed in a test that fed a 1080p file at full speed). This has not occurred with camera input at 30 fps. The cause is unverified.

## Unverified items

- **NPU processing times out for some models.** With some of the models that run the DepthToSpace operation on the NPU (10 of the 28 tested), the NPU processing does not complete and times out after about 31 seconds (2026-12-22). A model that runs after the timeout works normally. Doing the rearrangement (depth-to-space) on the CPU avoids the problem. The cause is unknown. Whether it also occurs on the stock kernel is unverified ([Super-resolution study](super_resolution.md)).
- **Whether a boot of 6.18.70 fails with the OSAL from before the fix is unverified.** No normal boot of 6.18.70 has failed. Under the conditions of the reproduction, an interrupt was pending when the clock was to stop with 6.18.70 as well ([Waiting for interrupts before a clock stops](#waiting-for-interrupts-before-a-clock-stops)). No test was run under these conditions with the OSAL from before the fix. The handling of a clock that cannot be recorded and the wait for interrupts when the device is released have not been executed on the board (they were verified by the test on the PC). Whether Axera's drivers contain a call that requests a stop of a clock with a spinlock held is also unverified.
- The functions of the video decoder, image analysis (`ax_ive`), stitching of multiple cameras (`ax_avs`) and audio are untested.
- HDR and the AI-based ISP (AI-ISP) are untested.
- When a program exits, the drivers sometimes print warnings. They have not affected operation. Whether they also appear on the stock kernel is unverified.
- The ranges that non-root programs may map were verified with the camera, the NPU and H.264. They may be insufficient for the decoder or the display.
