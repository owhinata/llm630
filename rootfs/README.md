# Root file system: Debian 13

Makes a small Debian 13 (trixie) for the [7.3 kernel](../kernel/7.3/README.md): network, SSH, adb,
GStreamer, OpenCV's `core` and `imgproc`, Axera's drivers and the libraries of their SDK.

```bash
kernel/7.3/build.sh    # once: the drivers and the SDK's libraries
rootfs/build.sh        # about 5 minutes; result: build/rootfs/rootfs.tar
```

It runs in Docker and needs Linux 6.7 or later on the computer. `rootfs.tar` contains Axera's files,
which may not be redistributed. The first run also builds ONNX Runtime; that took 14 minutes more on a
computer with 16 cores (2026-12-23).

| File | |
|---|---|
| `packages` | Debian packages; recommended packages are not added |
| `files/` | Files copied into the root file system |
| [`gst_axera/`](gst_axera/README.md) | GStreamer elements for the camera and the H.264 encoder |
| `onnxruntime/` | Builds [ONNX Runtime](https://onnxruntime.ai/) 1.32.0 and its benchmark, `onnxruntime_perf_test`, from the source; for [onnxruntime_benchmark](../apps/onnxruntime_benchmark/README.md), which also uses its headers |

- **Login:** the user `debian`; root cannot log in. SSH takes only the key
  `~/.ssh/llm630`, which `build.sh` makes when it does not exist (`SSH_KEY=FILE.pub` for another):
  `ssh -i ~/.ssh/llm630 debian@llm630.local`. There is no password: adb over USB (device `llm630`, the host
  name) and the serial console give a shell without asking, and `sudo` does not ask either. So whoever has
  the board in hand can become root.
- **Name:** on the local network the board answers to `llm630.local`, its host name with `.local` (multicast
  DNS, Avahi), so its address need not be known. The computer must look up such names too: with Linux, Avahi and
  `libnss-mdns` do that. The board itself finds other names that end in `.local`; in the test of 2026-12-24,
  looking up one that does not exist failed after 5.0 seconds. No services are published, only the name.
- **Locale:** `C.UTF-8`, the only one on the board. For a session over SSH, sshd sets `LANG` and `LC_ALL` to it
  (`SetEnv` in `files/etc/ssh/sshd_config.d/llm630.conf`), in place of what the computer sent for them; an `LC_TIME`
  or the like from the computer stays in the environment, and `LC_ALL` comes before it. Remove that line after
  adding locales.
- **Wi-Fi:** not set up; use `nmcli device wifi connect NAME --ask`. With a weak signal (below -70 dBm), the board
  looks for a better access point every 30 seconds, and nothing gets through for 1.7 seconds. To prevent that, tie
  the connection to one access point, with its BSSID from `nmcli device wifi list`:
  `sudo nmcli connection modify NAME wifi.bssid BSSID`, then `sudo nmcli connection up NAME`.
- **`/home`** is the microSD card: an ext4 file system with the label `home`. When no file system has this
  label, the board starts with the `/home` on the eMMC (tested with another label on the card, not with the card
  removed). To prepare a card, **which deletes everything on that partition**: unmount it, then
  `mkfs.ext4 -L home /dev/sdX1` on a computer.
- **Camera, NPU and encoders** work without root for users in the group `axera`, like `debian`. Through
  `/dev/mem` and Axera's drivers they can map only what the SDK needs, not the kernel's memory.
- **Axera's drivers** are loaded at boot, except [those not used yet](../kernel/6.18/README.md#axeras-drivers)
  (`files/etc/modules-load.d/axera.conf`). The libraries are in
  `/opt/axera/lib`.
- **Watchdog:** systemd uses it, so the kernel's reset after five minutes does not happen.

## Boot slots

The board has two slots, each with a kernel and a device tree. On ours, A has 7.3 and B the stock kernel.

| | Starts next |
|---|---|
| Power on | A |
| Reboot of Debian (A) after a good start | A |
| Reset of A before the start was marked as good (panic, watchdog) | B |
| `sudo boot-slot B`, then a reboot | B |
| Reboot of the stock system (B) | A |

`boot-good.service` marks a start as good, at the end of Debian's start. So the stock system comes up by itself
if Debian does not start; in a test without the mark, a kernel panic took 26 seconds to get there and a frozen
kernel 44. A panic or a freeze after the mark starts Debian again (by the boot loader's rule, not tested).
After the stock system the next reboot starts Debian again. `sudo boot-slot B` and a reboot start the stock
system. Both systems are in the same partition: if that is damaged, neither starts.

## Installation

[`install.sh`](../install.sh) at the top of the repository installs kernel and Debian over USB; see
[Install](../README.md#install). It unpacks `rootfs.tar` to `/debian13` of the stock root file system. The 7.3
kernel then starts it; the stock kernel still starts the stock system. The Debian before is in `/debian13.old`.

**Tested 2026-12-20** with a new `rootfs.tar` and Linux 6.18: started directly by the kernel, with `/home` on the card.
Wi-Fi, SSH, adb, the serial console, Python, [4K H.264 with GStreamer](gst_axera/README.md),
[camera_detect](../apps/camera_detect/README.md) and [npu_llm](../apps/npu_llm/README.md)
worked. Ethernet was not tested.

**Tested 2026-12-24** with Linux 7.3.10 and a `rootfs.tar` that has the modules of that kernel only, on a board
that had this system: `install.sh install` took 117 seconds, and Debian started in 18 seconds (`systemd-analyze`)
with the 14 modules of Axera's drivers and `/home` on the card. Wi-Fi, SSH (with the host key from before), adb,
the tests on the board of the four apps and 4K H.264 with GStreamer worked. The install from the stock system has not run with 7.3.

**Tested 2026-12-24** with a `rootfs.tar` that has Avahi, over Wi-Fi, from a computer with Linux and Avahi: the
computer found `llm630.local` (IPv4 and IPv6), `ping` and SSH with that name worked, and the board found the
computer by its `.local` name. The pages of [webrtc_detect](../apps/webrtc_detect/README.md) and
[camera_detect](../apps/camera_detect/README.md), started with `--address 0.0.0.0`, came from
`http://llm630.local:8080/` (`curl`). From a computer with `LANG=ja_JP.UTF-8`, a session
over SSH had `C.UTF-8` and no warnings of `locale` or `perl`, and a login no longer logged an error of `pam_env`.
The tests on the board of the four apps still passed. Not tested: Ethernet, two boards on one network, a
computer with Windows or macOS, the video in a browser that opened the page by name.
