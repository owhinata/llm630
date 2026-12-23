# The Linux 7.3 kernel

This page explains the configuration that runs Linux 7.3 (kernel.org's stable release 7.3.10) on this board. It is the configuration of [the Linux 6.18 kernel](kernel_6.18.md) moved to 7.3, and this page explains the differences from 6.18. Booting on the board and the main features were verified on 2026-12-23. The install with `./install.sh install` and the operation after it were verified on 2026-12-24 ([Test results](#test-results)).

7.3 is the default kernel of this system (since 2026-12-24; until then it was 6.18). `install.sh install` writes the 7.3 kernel, [the root file system](rootfs.md) contains the modules of 7.3, and the apps use the SDK that `kernel/7.3/build.sh sdk` extracts. 6.18 can be used on a board that has this system installed, by replacing only the kernel with `./install.sh kernel 6.18`.

## Build and install

Put the archive of Axera's SDK in `kernel/7.3/dl/` and run the following. For the complete procedure, see [Build and install](../setup/getting_started.md).

```bash
kernel/7.3/build.sh        # kernel, drivers and the SDK's libraries; the build artifacts are in build/kernel-7.3
rootfs/build.sh            # Debian with the modules of 7.3
./install.sh install       # installs the 7.3 kernel and Debian
./install.sh kernel 6.18   # replaces only the kernel with 6.18 (after kernel/6.18/build.sh)
./install.sh kernel 7.3    # goes back to 7.3
```

!!! danger "This overwrites the kernel on the eMMC"
    Use it only on the LLM630 Compute Kit. Do not power off the board until it finishes.

For the prerequisites, the steps and the error messages of `install.sh kernel`, see [Replace only the kernel](../setup/getting_started.md#replace-only-the-kernel).

- The stages of `build.sh` are the same as for 6.18 ([Stages of build.sh](kernel_6.18.md#stages-of-buildsh)).
- The `rootfs.tar` that `rootfs/build.sh` generates contains only the modules of 7.3. When the modules in `rootfs.tar` do not match the modules of the kernel build that it writes (`build/kernel-7.3`), `install.sh install` exits with an error before it connects to the board. It compares the content of every module (`.ko`) in the directory with the name of the release of the kernel that was built (`7.3.10+`). Run `rootfs/build.sh` again after `kernel/7.3/build.sh`.
- The modules of 6.18 and 7.3 are installed in separate directories (`/lib/modules/6.18.70+` and `/lib/modules/7.3.10+`). `install.sh kernel` adds the modules of the kernel that it writes to `/lib/modules`. When the kernel is replaced, the modules of the other one stay.
- If 7.3 fails to boot, the stock system in slot B boots automatically ([Boot slots and recovery](../setup/boot_slots.md)).

Source: [`install.sh`](https://github.com/owhinata/llm630/blob/14031f7f11b1d1015cf17b67c94c34b9dddbdbb6/install.sh#L392-L446) (`install` and `kernel`), [`check_rootfs()`](https://github.com/owhinata/llm630/blob/14031f7f11b1d1015cf17b67c94c34b9dddbdbb6/install.sh#L73-L120)

## Differences from 6.18

| Item | 6.18 | 7.3 |
|---|---|---|
| Base | `v6.18.70` | `v7.3.10` |
| onekvm's changes (136 files) | Applied without conflicts | 128 files are applied. The 8 files that conflict are excluded, and patch `0003` adds the changes of 7 of them for 7.3 |
| Patches | `0001`, `0002` | `0001` (for the cfg80211 and the workqueues of 7.3), `0002`, `0003`, `0004` |
| Preemption | None (`PREEMPT_NONE`) | Yes (`PREEMPT_LAZY`) |
| Device tree | `m5stack-llm630-compute-kit.dts` | The same as for 6.18. The DTB is identical byte for byte |
| Version string of the kernel | `6.18.70+` | `7.3.10+` |
| Size of `Image` | 13,776,904 bytes | 14,858,248 bytes |
| OSAL for Axera's drivers | `kernel/6.18/axera_osal/` | `kernel/7.3/axera_osal/`, with additions for the 2 items in "[Differences that the build does not detect](#differences-that-the-build-does-not-detect)" below and an implementation of the behavior of `strncpy()`. The clock functions (`osal_clk.c`) are the same file as for 6.18 |

- onekvm's commit and its base (`v6.18.57`) are the same as for 6.18. `build.sh prepare` excludes the 8 conflicting files from the diff and applies it with `git apply --3way`. Patch `0003` adds the changes of 7 of the 8 files, adapted to 7.3. The remaining file (`drivers/usb/dwc3/drd.c`) stays as in 7.3.10, because onekvm's change to it is only a comment. In `i2c-designware-platdrv.c`, unlike onekvm's change, the probe fails when an extra reset cannot be deasserted ([patch `0003`](https://github.com/owhinata/llm630/blob/21890a3e09e7d752f15c908a0597d554f41cb2b5/kernel/7.3/patches/0003-onekvm-changes-that-conflict-with-linux-7.3.patch)).
- On arm64, 7.3 does not offer `PREEMPT_NONE` or `PREEMPT_VOLUNTARY`. The stock 4.19 is built with `CONFIG_PREEMPT=y`, so Axera's object files are made for a kernel with preemption.

Source: [`build.sh`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/build.sh#L26-L30), [`versions.env`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/versions.env)

### Changes for the kernel API

Building the 6.18.70 configuration with 7.3.10 gave errors or warnings in the following places (2026-12-23).

| Target | Change in 7.3 | Fix |
|---|---|---|
| onekvm's clock driver | `round_rate` of `clk_ops` and `divider_round_rate()` do not exist | Rewritten with `determine_rate` (`0004`) |
| onekvm's Ethernet driver (stmmac) | The arguments of `fix_mac_speed` and `init` changed | Arguments adapted (`0004`) |
| ESP-Hosted-NG | The cfg80211 functions for keys and stations take the wireless device instead of the network device. The cookie of `mgmt_tx` is passed by value, and `probe_client` became `probe_peer` | Arguments adapted (`0001`) |
| ESP-Hosted-NG | `alloc_workqueue()` prints a warning at boot when neither `WQ_PERCPU` nor `WQ_UNBOUND` is given | `WQ_PERCPU` given (`0001`) |
| OSAL | `strncpy()` does not exist | The same behavior is implemented in the OSAL |

## Axera's drivers

Axera's drivers are the object files for 4.19, [relinked](axera_osal.md). The OSAL for 7.3 is in `kernel/7.3/axera_osal/`. It is the OSAL for 6.18 with additions for the differences described in "Differences that the build does not detect" below. The clock functions (`osal_clk.c`) were written for 7.3, and the same file was later added to the OSAL for 6.18. The conversion script (`prepare.py`) replaces 41 symbols with the `ax_compat_*` functions of the OSAL (36 for 6.18).

### Differences that the build does not detect

The types of the kernel functions (34) and data (5) that the object files call directly, and the layout of the structures (49 values), were compared between 6.18.70 and 7.3.10 (2026-12-23). The following 2 items differ. The link succeeds in both cases, so the build does not detect them.

| Difference | 6.18.70 | 7.3.10 | Affected drivers | Fix |
|---|---|---|---|---|
| Size of `struct semaphore` | 24 bytes | 16 bytes | `ax_cmm`, `ax_venc`, `ax_jenc` (they call `down()` and `up()` on semaphores that they allocate themselves) | `down()`, `down_interruptible()` and `up()` that work with the 4.19 layout are implemented in the OSAL, and the symbols are replaced |
| Arguments of `__platform_driver_register()` | 2 | 3 | `ax_avs` | A function in the OSAL creates a `struct platform_driver` of 7.3 from the structure in the 4.19 layout and registers it |

Source: [`osal_sync.c`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/axera_osal/osal_sync.c#L99-L172), [`osal_dev.c`](https://github.com/owhinata/llm630/blob/3b972e253d5cf4dccabe655f85eb52e56cb68984/kernel/7.3/axera_osal/osal_dev.c#L522-L602), [`prepare.py`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/axera_osal/prepare.py#L29-L43)

### Waiting for interrupts before a clock stops

The first boot of 7.3.10 failed, and the board switched to the stock system in slot B (2026-12-23). The console log of the failed boot was filled with an error message from the interrupt handler of `ax_venc`.

The cause was the initialization sequence of `ax_venc`.

- At the end of its probe, `ax_venc` runs one command on the encoder and stops the clock of the encoder without waiting for the interrupt. In the measurement, the clock stopped 316 µs after the start of the command, and the interrupt handler ran 25 µs after the start (2026-12-23, 7.3.10; timestamps of the kernel log when `ax_venc` was loaded by hand after boot).
- With its clock stopped, every register of the encoder reads as `0xdeadbeef`.
- If the CPU that receives the interrupt cannot handle it before the clock stops, the interrupt handler runs with the clock stopped. The handler cannot clear the interrupt source, so the interrupt occurs again and again, and the CPU hangs.
- While the kernel prints one line to the serial console (115200 bps), interrupts are disabled on that CPU. One line takes about 8 ms (calculated from the baud rate). That console output delayed the interrupt in the failed boot is an inference.

The steps to reproduce it and the result are as follows (2026-12-23, 7.3.10). The modules cannot be unloaded, so the board was rebooted with a configuration that does not load `ax_venc` and `ax_jenc` at boot. The configuration is the 2 lines `blacklist ax_venc` and `blacklist ax_jenc` in a temporary configuration file in `/etc/modprobe.d/` (for example, `/etc/modprobe.d/llm630-test-venc.conf`). `modprobe` reads only files whose names end in `.conf`. In this state, `ax_venc` was loaded on CPU1 (`modprobe ax_venc`) while CPU0, which receives the interrupt, printed kernel messages continuously. Every test on this page that loads `ax_venc` was carried out after a reboot with this configuration, one reboot per load. With the builds after the counters were added, the counters were checked to be 0 before the load. After the tests, the configuration file was deleted and the board was rebooted. The interrupt count of `ax_venc` was 109,976 about 1 second after the load and 264,433 one second later. When the clock of the encoder was enabled by a write to its register, the interrupts stopped.

As a fix, a wait for interrupts was added to the function of the OSAL that stops a clock (`AX_OSAL_DEV_clk_disable_unprepare()`).

- It records the device that got the clock. When it cannot record it (a failed memory allocation), it releases the clock, and the function that gets the clock (`AX_OSAL_DEV_devm_clk_get()`) returns an error. Of the 8 drivers that get a clock, `ax_npu` and `ax_vo` compare the return value only with NULL and continue with the error value (verified by disassembling the object files). For this reason, the clock functions of the OSAL return without calling the clock functions of the kernel when they are given an error value.
- Before the clock stops, it waits until the interrupts of that device (those with a registered handler) are no longer pending in the interrupt controller. This wait is at most 100 ms for all interrupts of the device together. After that, it waits for a running handler to finish (this time is not part of the 100 ms).
- If an interrupt is still pending after 100 ms, it returns to the caller without stopping the clock. It then checks every 20 ms and stops the clock after the interrupt has been handled. This check carries out only the stops that were deferred before it. A stop that the driver requests after the check stays deferred until the next check.
- While the stop is deferred, the driver sees the clock as stopped (`AX_OSAL_DEV_clk_is_enabled()`). If the driver enables the clock again in that time, the deferred stop is cancelled and the clock keeps running.
- When it is called from a context that cannot sleep (with a spinlock held or with interrupts disabled), it neither checks the interrupts nor stops the clock there, because both acquire a mutex. It defers the stop and queues the work without specifying a delay. When the work runs, it checks the state of the interrupts and stops the clock if none is pending. If one is pending, it then checks every 20 ms.
- In a configuration in which the kernel does not count preemption (`CONFIG_PREEMPT_COUNT` disabled), `in_atomic()` cannot detect a caller that holds a spinlock with interrupts enabled. In this configuration, every call is handled like a call from a context that cannot sleep. The caller does not check the interrupts, and the work checks the interrupts and stops the clock. The configuration of `kernel/6.18` (`PREEMPT_NONE`) is such a configuration. With the configuration of 7.3 (`PREEMPT_LAZY`), `CONFIG_PREEMPT_COUNT` is enabled.
- If a stop is deferred when the device is released, it waits for the interrupts once more, for at most 100 ms. If an interrupt with a registered handler is still pending after that, it releases the clock without stopping it and writes a warning to the kernel log.
- `/sys/module/ax_osal/parameters/clk_irq_waits` shows how many times it waited, `clk_late_stops` shows how many times it deferred the stop because an interrupt was pending, and `clk_atomic_stops` shows how many times it passed the stop to the work without checking the interrupts. `clk_late_stops` increases after a caller has waited for 100 ms. In the work, it increases when the first check of a stop that the caller passed without checking the interrupts finds a pending interrupt. The work does not count a deferred stop again while it has already counted one for the same clock handle (the one that `AX_OSAL_DEV_devm_clk_get()` returned). A deferred stop of another clock of the same device is counted separately, even when the same interrupt causes it. A caller that has waited for 100 ms counts every stop that it defers. A stop that follows after the driver has enabled the clock again and so cancelled the deferred stop is counted as a new stop. `clk_atomic_stops` increases on a call from a context that cannot sleep and, on a kernel with `CONFIG_PREEMPT_COUNT` disabled, on every stop. The 3 counters are shared by all devices. They are atomic variables (`atomic_t`), so that no increment is lost when several CPUs update them at the same time.

The following tests were run with the first implementation, which stopped the clock after 100 ms (2026-12-23). The module was loaded 7 times under the conditions above, and the interrupt occurred only once each time. In the 2 runs after the counter was added, `clk_irq_waits` went from 0 to 1 both times. A normal boot succeeded 3 times in a row.

The deferred stop (the third and fourth items above) was added after the review of the PR and was verified on the board (2026-12-23, 7.3.10). To delay the handling of the interrupt by more than 100 ms, the thread that prints kernel messages to the serial console was pinned to CPU0 and given a higher priority (`SCHED_FIFO`), and the baud rate was lowered to 9600 bps. `ax_venc` was loaded on CPU1 while 20 messages were printed, each of which takes about 0.3 seconds to print. The result is as follows (one measurement; the times are from the kernel log, and the clock state is the register value read every 2 ms).

| Point in time | Time from the start of the command | Clock of the encoder |
|---|---|---|
| Limit of the wait for the interrupt (`clk_late_stops` went from 0 to 1) | 102 ms | Running |
| The interrupt handler ran | 305 ms | Running |
| The clock stopped | 330 ms | Stopped |

The interrupt of `ax_venc` occurred only once. In one run without the higher priority of the printing thread (one line took about 1 second), the interrupt was not delayed (it was handled 34 µs after the start of the command). In one run with the implementation that measured the limit with `jiffies`, the limit was 97 ms under the same conditions as the table (with the higher priority of the printing thread). The cause of the limit being shorter than 100 ms is presumed to be that `jiffies` falls behind while the CPU that updates it has interrupts disabled (not confirmed). The 102 ms in the table was measured after the limit was changed to be measured with `ktime`.

Sequences that are hard to produce on the board, such as the driver enabling and stopping the clock right after a check, are verified by a test on the PC ([`tests/osal_clk.sh`](https://github.com/owhinata/llm630/blob/a5a14c68751fd85aee0288f301c4c890799eecc0/tests/osal_clk.sh)). This test builds the `osal_clk.c` of `kernel/6.18` and of `kernel/7.3` (the same content) for the PC and runs it on a mock that takes the place of the kernel's functions. It runs each file in a configuration with `CONFIG_PREEMPT_COUNT` enabled (21 cases) and in one with it disabled (20 cases). The mock keeps apart whether the caller can actually sleep and whether the kernel can detect that. There are 3 kinds of callers: one that can sleep, one that holds a spinlock and one that has interrupts disabled. In the configuration with `CONFIG_PREEMPT_COUNT` disabled, the `in_atomic()` of the mock does not report a held spinlock.

The test verifies the following 3 points.

- The clock does not stop while an interrupt with a registered handler is pending.
- No function that acquires a mutex or sleeps is called when the caller cannot sleep or while the OSAL holds a spinlock.
- A clock that could not be recorded is not given to the driver.

What this test verified is that the check of the interrupts and the stop move to the work for the calls that the OSAL judges as unable to sleep and for all calls in the configuration with `CONFIG_PREEMPT_COUNT` disabled. Whether Axera's drivers contain a call that requests a stop of a clock with a spinlock held is unverified.

The cases above run 1 device on 1 thread. Several devices that request a stop at the same time are verified by a separate program ([`count.c`](https://github.com/owhinata/llm630/blob/a5a14c68751fd85aee0288f301c4c890799eecc0/tests/osal_clk/count.c)). It runs 4 devices on 4 threads with the thread sanitizer (`-fsanitize=thread`) enabled. Each thread runs 2000 times a sequence in which a caller that holds a spinlock requests a stop while the interrupt is pending, and at the end it releases the device with the interrupt still pending. At the end, the program verifies that the values of the 3 counters match the counts derived from this sequence (`clk_atomic_stops`: the 8004 requested stops; `clk_late_stops`: the 8000 times the work found a pending interrupt; `clk_irq_waits`: the 4 waits when the devices were released). This is a verification with threads on the PC. Races between the CPUs of the board were not verified.

The handling of a clock that cannot be recorded (the first item above) and of calls from a context that cannot sleep (the fifth item above) was added after the measurement on the board described above. The build with these two was written to the board and verified on 2026-12-23 ([Test results](#test-results)). However, the handling of a clock that cannot be recorded has never been executed on the board. It was verified only by the test on the PC. With 7.3.10, `clk_atomic_stops` stayed 0 after the boot, the app tests, H.264 encoding (120 frames) and loading `ax_venc` (2026-12-23 and 2026-12-24), so within this range no stop was requested from a context that cannot sleep. The handling that passes the stop to the work was itself executed with 6.18.70, for every stop (2026-12-24). However, 6.18 cannot tell whether a call holds a spinlock.

The handling of the configuration with `CONFIG_PREEMPT_COUNT` disabled (the sixth item above), the wait for interrupts when the device is released (the seventh item above), the increase of `clk_late_stops` by the work, the counting of a stop after a cancelled deferred stop as a new stop and the atomic update of the counters were added after later reviews of the PR (2026-12-24). The build with this change was written to the board and verified with 6.18.70 and with 7.3.10 on the same day (for 7.3.10, see [Test results](#test-results); for 6.18.70, see [Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md#waiting-for-interrupts-before-a-clock-stops)). With 6.18.70, the work carried out every stop, and in the reproduction of the race the work found a pending interrupt. The wait for interrupts when the device is released, the counting of a stop after a cancelled deferred stop and simultaneous updates of the counters from several CPUs were not produced on the board. These 3 were verified only by the test on the PC.

This race comes from the initialization sequence of the driver. With 6.18.70, which uses the same object files, an interrupt was also pending when the clock was to stop under the conditions of the reproduction (in 2 of 3 runs on 2026-12-23, and in 2 of 5 runs on 2026-12-24). The same `osal_clk.c` is therefore also in the OSAL of `kernel/6.18`. For the results with 6.18.70, see [Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md#waiting-for-interrupts-before-a-clock-stops).

Source: [`osal_clk.c`](https://github.com/owhinata/llm630/blob/376757c600bda3537b22f56c1c6d9f76a77506c6/kernel/7.3/axera_osal/osal_clk.c#L27-L386)

## Test results

On 2026-12-23, 7.3.10 with the wait for interrupts was written to slot A and verified. The kernel was written twice. The second build fixes the warning of `alloc_workqueue()` that the first build printed at boot. The row "Kernel log" is the result of the second build, and the other rows and figures are results of the first build. The boot, the modules loaded at boot, Wi-Fi, the app tests (4 apps) and H.264 encoding (120 frames) were also verified with the second build. Both builds predate the changes made after the review of the PR (the deferred clock stop, the check of the I2C reset, and the order of the steps of `install.sh kernel`). The results of the build with these changes follow the table.

| Item | Result |
|---|---|
| Boot | Debian booted from slot A. 24 seconds from the reboot to the response of adb |
| Kernel log | 5 lines contain `fail`, `error` or `Cannot`, the same as with 6.18.70. The warning of `alloc_workqueue()` was not printed |
| Modules | The 14 modules loaded at boot (`ax_osal` and Axera's 13). `ax_avs`, `ax_vdec`, `ax_ive` and `ax_audio` loaded with `modprobe` without errors, and their device files were created |
| Wi-Fi, eMMC, microSD, adb | Worked |
| Thermal throttling | With an emulated temperature, the frequencies dropped to 800 MHz (CPU) and 594 MHz (NPU) at 107 ℃ and to 208 MHz (CPU) and 416 MHz (NPU) at 114 ℃, and returned to the original values at 102 ℃ (the same as with 6.18) |
| camera_detect | All 3 tests passed. 60 frames, 24.3 fps, no dropped frames |
| webrtc_detect | All 3 tests passed. 60 frames, 24.3 fps, no dropped frames |
| npu_llm, onnxruntime_benchmark | All 3 and all 7 tests passed |
| H.264 encoding | `axcamerasrc ! axh264enc` encoded 120 frames of 3840 × 2160. The PC decoded them without errors |
| JPEG encoding | `camera_detect --save` saved a 1280 × 720 JPEG. The PC decoded it |
| Continuous run | H.264 encoding of 3600 frames with a load on both CPUs (124 seconds, 29.0 fps) |

The build with the changes made after the review of the PR was verified on the same day by running `./install.sh kernel 7.3`, `./install.sh restore` and `./install.sh kernel 7.3` in this order. The handling of a clock that cannot be recorded and of calls from a context that cannot sleep was added after this verification, so it is not part of this build. The results of the build with these two follow the next table.

| Item | Result |
|---|---|
| `install.sh kernel 7.3` | Succeeded 2 times (45 seconds, 43 seconds). The backup holds the modules of the kernel before the write (`modules-7.3.10+.tar`, 7,700,480 bytes) |
| `install.sh restore` | Succeeded with the first of these backups (17 seconds). After a reboot, the board started with the kernel and the modules from before the write |
| Boot, modules, I2C | Debian started and loaded the 14 modules of the boot. Both I2C adapters were created. The lines of the kernel log with `fail`, `error` or `Cannot` are the same 5 lines as before the changes |
| App tests | All tests passed: 3 each for camera_detect, webrtc_detect and npu_llm, and 7 for onnxruntime_benchmark |
| H.264 encoding | 120 frames were encoded with `axcamerasrc ! axh264enc`. The interrupt count of `ax_venc` increased by 120, and `clk_irq_waits` and `clk_late_stops` stayed 0 |

The build with the handling of a clock that cannot be recorded and of calls from a context that cannot sleep was written with `./install.sh kernel 7.3` on the same day and verified. Before this write, slot A held 6.18.70, which had been written with `./install.sh kernel 6.18` to verify the wait for interrupts on 6.18.

| Item | Result |
|---|---|
| `install.sh kernel` | Replacing 7.3.10 with 6.18.70 (43 seconds) and replacing 6.18.70 with 7.3.10 (45 seconds) succeeded |
| Boot, modules, I2C | Debian started and loaded the 14 modules of the boot. Both I2C adapters were created. The lines of the kernel log with `fail`, `error` or `Cannot` are the same 5 lines |
| App tests | All tests passed: 3 each for camera_detect, webrtc_detect and npu_llm, and 7 for onnxruntime_benchmark |
| H.264 encoding | 120 frames were encoded with `axcamerasrc ! axh264enc`. The interrupt count of `ax_venc` increased by 120, and `clk_irq_waits`, `clk_late_stops` and `clk_atomic_stops` stayed 0 |
| Deferred clock stop | `ax_venc` was loaded under the same conditions as in the measurement above (1 run). The limit of the wait for the interrupt passed 101 ms after the start of the command, the interrupt handler ran 317 ms after it, and the OSAL logged the completion of the stop 341 ms after it (times of the kernel log). The interrupt occurred only once, `clk_late_stops` was 1 and `clk_atomic_stops` was 0 |

The handling of the configuration with `CONFIG_PREEMPT_COUNT` disabled, the wait for interrupts when the device is released, the change in how `clk_late_stops` is counted (the increase by the work, and the counting of a stop after a cancelled deferred stop as a new stop) and the atomic update of the counters were added after this verification. The build with this change was written with `./install.sh kernel 6.18` and then `./install.sh kernel 7.3` on 2026-12-24 and verified. The results with 7.3.10 are as follows. For the results with 6.18.70, see [Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md#waiting-for-interrupts-before-a-clock-stops).

| Item | Result |
|---|---|
| `install.sh kernel` | Replacing 7.3.10 with 6.18.70 (43 seconds) and replacing 6.18.70 with 7.3.10 (45 seconds) succeeded |
| Boot, modules, I2C | Debian started and loaded the 14 modules of the boot. Both I2C adapters were created. The lines of the kernel log with `fail`, `error` or `Cannot` are the same 5 lines |
| App tests | All tests passed: 3 each for camera_detect, webrtc_detect and npu_llm, and 7 for onnxruntime_benchmark |
| H.264 encoding | 120 frames were encoded with `axcamerasrc ! axh264enc`. The interrupt count of `ax_venc` increased by 120, and `clk_irq_waits`, `clk_late_stops` and `clk_atomic_stops` stayed 0 |
| Deferred clock stop | `ax_venc` was loaded under the same conditions as in the measurement above (1 run; after a reboot, and with all 3 counters at 0 before the load). The limit of the wait for the interrupt passed 101 ms after the start of the command, the interrupt handler ran 317 ms after it, and the OSAL logged the completion of the stop 341 ms after it (times of the kernel log; in milliseconds, the 3 times are the same as in the measurement of 2026-12-23). The interrupt occurred only once, `clk_irq_waits` and `clk_late_stops` increased from 0 to 1, and `clk_atomic_stops` stayed 0 |

`./install.sh install` with 7.3 as the default kernel was verified on 2026-12-24. The condition was an update of a board that already had this system installed (7.3.10 running from slot A). The `rootfs.tar` was generated again so that it contains only the modules of 7.3.10. The kernel and the device tree are the same build as before the write. The apps were built again with the SDK of `kernel/7.3`. The results are from one run.

| Item | Result |
|---|---|
| `install.sh install` | Succeeded (117 seconds). The backup holds the 15 partitions involved in booting and the modules of the kernel before the write (`modules-7.3.10+.tar`) |
| Boot, modules | Debian booted from slot A, and no unit failed. The boot time was 18.3 seconds (`systemd-analyze`; kernel 2.5 seconds, user space 15.9 seconds). The 14 modules of the boot were loaded. `/lib/modules` holds only `7.3.10+`. No line of the kernel log contains `BUG`, `WARNING:`, `Oops` or `Call trace` |
| App tests | All tests passed: 3 each for camera_detect, webrtc_detect and npu_llm, and 7 for onnxruntime_benchmark |
| H.264 encoding (120 frames) | 120 frames were encoded with `axcamerasrc ! axh264enc`. The interrupt count of `ax_venc` increased by 120, and `clk_irq_waits`, `clk_late_stops` and `clk_atomic_stops` stayed 0 |
| Continuous run (18000 frames) | 18000 frames were encoded with `axcamerasrc ! axh264enc` in one run (22 minutes 18 seconds, 13.5 fps on average). The interrupt count of `ax_venc` increased by 18000, and `clk_irq_waits`, `clk_late_stops` and `clk_atomic_stops` stayed 0. The SoC temperature reached at most 67.3 ℃ (values recorded every 30 seconds, from about 17 minutes after the start to the end). After the run, no unit had failed, and no line of the kernel log contained `BUG` |

In the continuous run of 18000 frames, the frame rate of the camera was 12 fps for most of the time. The cause is that auto exposure lengthened the exposure time to 80 ms in a dark room. The setting of the sensor stayed at 30 fps. This does not come from the difference between the kernels: with 6.18, the frame rate has also dropped to 11 to 25 fps in a dark room (2026-12-20). At frame 11486 from the start, while the frame rate was 12 fps, the input from the camera had dropped no frames (one reading of the statistics of VIN). In the last 2 minutes or so, the room became brighter, the exposure time became 10 ms and the frame rate became 30 fps. The SoC temperature was 54.6 to 57.1 ℃ while the frame rate was 12 fps, and rose from 63.6 ℃ to 67.3 ℃ after it became 30 fps.

## Unverified items

- The behavior on errors of the changes made after the review of the PR. A failure to deassert the extra I2C reset and a failure while the modules in `/lib/modules` are replaced were not produced on the board. The failure while the modules are replaced was verified on the PC with a test that simulates the failures ([`tests/install_modules.sh`](https://github.com/owhinata/llm630/blob/14031f7f11b1d1015cf17b67c94c34b9dddbdbb6/tests/install_modules.sh)) and on the board with a run on a directory under `/tmp`.
- The behavior when a stop of a clock is requested from a context that cannot sleep, and the behavior when a clock cannot be recorded. With 7.3.10, `clk_atomic_stops` was 0 after the boot, the app tests (4 apps), H.264 encoding (120 frames) and loading `ax_venc` (2026-12-23 and 2026-12-24). Within this range, no stop was requested from a context that cannot sleep. The handling that passes the stop to the work was itself executed with 6.18.70, for every stop (2026-12-24). However, 6.18 cannot tell whether a call holds a spinlock, so it is unknown whether there were such calls. Whether Axera's drivers request a stop from a context that cannot sleep in processing outside the verified range was not checked. The handling of a clock that cannot be recorded has never been executed on the board. It was verified only by the test on the PC.
- The wait for interrupts when the device is released, the counting of a stop after a cancelled deferred stop and simultaneous updates of the counters from several CPUs. These 3 were not produced on the board. The values of the counters when several devices request a stop at the same time were verified only with threads on the PC.
- A continuous run of 10 minutes or longer at 30 fps. Most of the continuous run of 22 minutes 18 seconds on 2026-12-24 was at 12 fps (30 fps only in the last 2 minutes or so).
- `./install.sh install` from the stock system. The path that writes the 7.3 kernel and copies the stock kernel to slot B has not been run with 7.3 (the verification of 2026-12-24 was an update of a board that already had this system installed).
- The performance figures (detection time, token generation speed and others) were not measured again with 7.3.
- Ethernet (communication over a connected cable) and Bluetooth.
- Processing that uses `ax_vdec`, `ax_ive`, `ax_avs` or `ax_audio`. They were verified only as far as loading and the creation of the device files.
- Why the boot failure, which has not occurred with 6.18.70, occurred with 7.3.10 before the fix.
- Whether 6.18.70 with the OSAL from before the fix repeats the interrupt as 7.3.10 did, under the same conditions as in the reproduction. With the OSAL with the fix, an interrupt was also pending when the clock was to stop with 6.18.70, under the conditions of the reproduction: in 2 of 3 runs with the implementation in which the caller waits for the interrupts in place (2026-12-23), and in 2 of 5 runs with the current implementation, in which the work carries out every stop (2026-12-24).
- The automatic switch after a failed boot was verified once, at the first boot. The time of the switch after a panic or a hang was not measured with 7.3 ([Boot flow](boot_flow.md)).
