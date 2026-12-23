# Linux 7.3 for the LLM630 Compute Kit

```bash
kernel/7.3/build.sh       # builds in Docker; results in build/kernel-7.3
```

The kernel of this system: [`install.sh install`](../../README.md#install) writes it, the
[root file system](../../rootfs/README.md) has its modules, and the apps take Axera's SDK from here
(`build.sh sdk`). Until 2026-12-24 that was [Linux 6.18](../6.18/README.md), which a board with this system can
still use: `./install.sh kernel 6.18` replaces only the kernel, and `./install.sh kernel 7.3` goes back.

It is the setup of Linux 6.18 on kernel.org's stable 7.3 (7.3.10): the changes of
[onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e), the same device tree (the
DTB is the same, byte for byte), configuration and first program, the Wi-Fi driver, and Axera's drivers with
our OSAL. This page has what differs; the rest is in the page of 6.18.

**Runs in slot A with our Debian (tested 2026-12-23):** the 14 modules of Axera's drivers load at boot.
Wi-Fi, eMMC, microSD, adb and the frequency limits by temperature work, and so do the tests on the board
of camera_detect, webrtc_detect, npu_llm and onnxruntime_benchmark, 4K H.264 with GStreamer, and JPEG.
`ax_vdec`, `ax_ive`, `ax_avs` and `ax_audio` load and make their devices. Ethernet was not tested with a
cable. `install.sh kernel 7.3`, `restore` of its backup and
`kernel 7.3` again brought the board to the build before and back, with the modules of each.
`install.sh kernel 6.18` and `kernel 7.3` brought it to 6.18.70 and back.

**Installed with `install.sh install` (tested 2026-12-24)** on a board that had this system, with a root file
system that has the modules of 7.3.10 only: it took 117 seconds, and the board started in 18 seconds
(`systemd-analyze`). The tests on the board of the four apps passed. GStreamer encoded 18000 frames of the camera
to H.264 in one run of 22 minutes, the longest test so far: the camera gave 12 frames per second for most of it,
in a dark room, and 30 at the end; the chip reached 67 °C, and the three counters of the clocks (below) stayed 0.
The install from the stock system has not run with 7.3.

`install.sh kernel` keeps the modules of both kernels in `/lib/modules`, saves the kernel and the device tree
of slot A and the modules of that kernel in `backups/`, and asks before it writes.

| File | Difference from 6.18 |
|---|---|
| `versions.env` | `LINUX_STABLE_TAG=v7.3.10` |
| `build.sh` | Leaves out eight files of onekvm's changes, which do not fit 7.3 |
| `patches/0001` | ESP-Hosted-NG with the cfg80211 and the workqueues of 7.3 |
| `patches/0003` | Changes for seven of the eight files. The comment-only change in `drd.c` is omitted. The I2C probe fails when an extra reset cannot be released; onekvm's goes on |
| `patches/0004` | onekvm's clock and Ethernet drivers with the interfaces of 7.3 |
| `axera_osal/` | Below |

## Axera's drivers

Their objects are made for 4.19. Linux 7.3 differs from 6.18 in two places that the build does not show:

- `struct semaphore` has 16 bytes, not 24. `ax_cmm`, `ax_venc` and `ax_jenc` call `down()` and `up()` with
  semaphores of their own, so the OSAL has these functions for the layout of 4.19.
- `__platform_driver_register()` has a third argument. Only `ax_avs` calls it; the OSAL registers a driver
  of this kernel in its place.

This kernel preempts (`PREEMPT_LAZY`; on arm64, 7.3 offers nothing less). Linux 6.18 here does not, and
the stock 4.19, for which the objects are made, does.

`ax_venc` starts a command at the end of its probe and stops the clock of the encoder about 0.3 ms later,
without waiting for the interrupt. When the processor cannot take the interrupt in that time, the handler finds
the clock off, cannot clear the interrupt and is called without end. The first start of 7.3 failed with this
handler called without end. Loading `ax_venc` while the processor that takes the interrupt writes lines to the
serial console reproduces it (measured); that console output delayed the interrupt in that first start is an
inference.

The OSAL (`axera_osal/osal_clk.c`, the same file as in `kernel/6.18`) waits for the interrupts of a device
before it stops the device's clock, up to 100 ms. When an interrupt is still pending then, the clock stays on
and stops after the interrupt has been answered. `/sys/module/ax_osal/parameters/clk_irq_waits` counts the
waits and `clk_late_stops` the clocks that stayed on. With the interrupt of `ax_venc` held back for 0.3 s, the
clock stayed on until 25 ms after the handler had run, and the interrupt came once (measured 2026-12-23).

Two cases were added after that measurement. The build with them runs on the board (2026-12-23) and showed
the late stop again. With 7.3.10 the board has not gone through either case. The first one runs with 6.18.70,
for every stop (2026-12-24, below); the second has only run in the test on the computer:

- A caller that cannot sleep leaves both the check and the stop to a work (`clk_atomic_stops` counts these;
  with 7.3.10 it stayed 0 through the start, the tests of the apps, H.264 and the loading of `ax_venc`).
- A driver gets a clock only when the OSAL could record whose it is. Otherwise it gets an error.

Two more were added after a review (2026-12-24). The build with them runs on the board with 6.18.70 and
with 7.3.10 (2026-12-24): on 6.18.70 the work did every stop and found the interrupt pending in 2 of 5 runs
of the reproduction; on 7.3.10 the late stop showed again and `clk_atomic_stops` stayed 0. The board has not
gone through the second case; only the test on the computer has:

- A kernel that does not count preemption (`kernel/6.18`) cannot tell a caller that holds a spinlock from one
  that may sleep. There every caller leaves the check and the stop to the work. The kernel of 7.3 counts
  preemption, so a caller that may sleep still waits itself.
- When a device goes away while a stop is put off, its interrupts get up to 100 ms once more. If one is still
  pending and still has its handler, the clock is left on.

`tests/osal_clk.sh` runs this code on the computer, without a board, once as a kernel that counts preemption
and once as one that does not. It also runs 4 devices on 4 threads under the thread sanitizer: the three
counters are atomic, for the clocks of all devices.
