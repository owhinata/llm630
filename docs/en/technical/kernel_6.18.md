# The Linux 6.18 kernel

This page explains the source structure and the build of the Linux 6.18 kernel. 6.18 was the default kernel until 2026-12-24. The current default is [the Linux 7.3 kernel](kernel_7.3.md). The base is kernel.org's stable release (currently 6.18.70). The changes for the AX630C, the device tree of this board and the Wi-Fi driver are added to it. The drivers for the camera and the NPU are Axera's drivers, [relinked](axera_osal.md), and are not included in the kernel source tree.

What this page explains (the source structure, the stages of `build.sh`, the device tree and the kernel configuration) applies to both 6.18 and 7.3, except where it names a version.

To use 6.18, put the archive of Axera's SDK in `kernel/6.18/dl/`, run `kernel/6.18/build.sh`, and replace only the kernel with `./install.sh kernel 6.18`. To go back to 7.3, run `./install.sh kernel 7.3` ([Replace only the kernel](../setup/getting_started.md#replace-only-the-kernel)).

## Source structure

```mermaid
flowchart LR
  ST["kernel.org's stable release<br>v6.18.70"] --> SRC["Kernel source"]
  OK["onekvm's own changes<br>AX620E clocks, pins and so on"] --> SRC
  ESP["ESP-Hosted-NG<br>Wi-Fi, Bluetooth driver"] --> SRC
  OWN["This repository<br>device tree, configuration, patches, init"] --> SRC
  SRC -- "kernel" --> OUT["Image, modules, DTB"]
  OUT -- "sign" --> SIGN["kernel_signed.img<br>dtb_signed.img"]
  SDK["Axera's SDK<br>axera_osal/ (this repository's OSAL implementation)"] -- "axera" --> AX["ax_osal, ax_*.ko"]
  SRC --> AX
```

The `prepare` stage combines the 4 inputs on the left into one source tree. The labels on the arrows are the names of the [stages of `build.sh`](#stages-of-buildsh). The versions of all inputs are pinned in [`versions.env`](https://github.com/owhinata/llm630/blob/e7a4198d385b34144b6fc811310a651d066b744d/kernel/6.18/versions.env).

| Input | Version | Role |
|---|---|---|
| kernel.org's stable release | `v6.18.70` | Base |
| [onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e) | 6.18.57 with onekvm's own commits added | Clocks, pins, resets and so on of the AX620E family. For the NanoKVM Pro (AX630C) |
| [ESP-Hosted-NG](https://github.com/espressif/esp-hosted) | `7fdc45a` (NG-1.0.3.0.2) | Wi-Fi and Bluetooth of the ESP32-C6 |
| Arm GNU Toolchain | 14.2.Rel1 (GCC 14.2) | Compiler |
| Tools from [dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux) | `3c041ab` | Compression and signing of the images |
| Axera's SDK | V3.0.0 | Object files of the drivers, and libraries for apps. Users obtain it themselves |

### Why the kernel.org stable release is the base

The onekvm tree is still at 6.18.57, while kernel.org's 6.18 keeps receiving updates (checked on 2026-12-21). For this reason, kernel.org's stable release is the base, and only onekvm's own changes are applied on top of it.

- The onekvm tree is kernel.org's `v6.18.57` with onekvm's own commits (49, not counting merge commits) added. Their own changes cover 136 files and about 30,000 lines (examined on 2026-12-21).
- `build.sh` creates the diff between `v6.18.57` and onekvm's commit and applies it to the stable release with `git apply --3way`. It does not fetch the history, so it fetches only 3 commits.
- The diff applied to 6.18.70 without conflicts. The resulting source was identical to onekvm's 6.18.57 with kernel.org's diff (from 6.18.58 to 6.18.70) applied, except for the 2 files that the patches of this repository change (2026-12-21).

To update to a newer stable release, change `LINUX_STABLE_TAG` and `LINUX_STABLE_COMMIT` in `versions.env`. If a change in the stable release overlaps with a change of onekvm, `build.sh prepare` reports a conflict and stops. It stops before it applies the patches in `patches/`, so in that case you have to resolve the conflict manually and change `build.sh` accordingly. No conflict has occurred up to 6.18.70, so this procedure is unverified for updates of the 6.18 stable release. With 7.3.10, 8 files conflicted. [`kernel/7.3/build.sh`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/build.sh#L26-L30) applies the diff without those 8 files and adds the changes for 7.3 with a patch.

## Stages of build.sh

When run without arguments, `kernel/6.18/build.sh` runs the following stages in order. When the name of a stage is given as the argument, it runs only that stage. The build runs in a Docker container (Ubuntu 22.04).

| Stage | Description |
|---|---|
| `fetch` | Downloads the compiler, the kernel, the Wi-Fi driver and the signing tools |
| `prepare` | Checks out the stable release and adds onekvm's diff, the Wi-Fi driver, the patches, the device tree and the initramfs to the source tree. Local changes to the source tree are discarded |
| `config` | Generates `.config` from `ax630c_nanokvm_pro_defconfig` plus `llm630.config`, and verifies that every option took effect |
| `kernel` | Builds `init`, `Image`, the modules and the DTB |
| `sdk` | Extracts the headers and libraries for apps from Axera's SDK |
| `axera` | Builds Axera's drivers for this kernel from the object files in the SDK |
| `install` | Collects the build artifacts in `build/kernel-6.18` |
| `sign` | Compresses and signs `Image` and the DTB ([image format](boot_flow.md)) |

- `prepare` copies the device tree into the kernel source tree. After you change `m5stack-llm630-compute-kit.dts`, run the stages again from `prepare`. Running `kernel` alone does not update the DTB (checked on 2026-12-21).
- The version string of the kernel is `6.18.70+`. The modules are installed in `/lib/modules/6.18.70+`.
- Use a kernel and modules from the same build. The kernel does not detect a mismatch between builds.

Source: [`build.sh`](https://github.com/owhinata/llm630/blob/2310fe161fab111f058e3df9bdacf9067b7ccb1d/kernel/6.18/build.sh#L59-L184)

## Device tree

[`m5stack-llm630-compute-kit.dts`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts) includes onekvm's `ax620e.dtsi` and describes the parts specific to this board. The addresses and the tuning values follow the stock 4.19 device tree.

The main differences from onekvm's board (the NanoKVM Pro) are as follows.

| Item | NanoKVM Pro | LLM630 Compute Kit |
|---|---|---|
| Memory for Linux | 1 GiB | 1536 MiB. Axera's drivers use the rest ([Board overview](board.md)) |
| eMMC | — | The clock delay values are different |
| Wi-Fi | AIC8800 | ESP32-C6 (ESP-Hosted-NG) |
| LED | — | `boot`, `running` |
| Ethernet | JL2xxx, RGMII | The same |

The following were added for this board.

- **Memory and `ramoops`**: `ramoops` is placed in the same memory area as with the stock kernel, so that either kernel can read the log.
- **Reboot**: The ATF of this board does not implement PSCI `SYSTEM_RESET`, so the board reboots by a write to a register (`syscon-reboot`).
- **eMMC, microSD, SDIO**: The timing values are the same as in the stock device tree.
- **ESP32-C6**: `mmc-pwrseq-simple` controls the enable signal, and the kernel waits 1.5 seconds before it detects the SDIO device.
- **Nodes for Axera's drivers**: The nodes of the NPU, the ISP, the VPP, the encoders and so on, and the frequency tables ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)).
- **Thermal limits**: Explained in [Thermal throttling](thermal.md).

### U-Boot corrupts the end of the device tree

U-Boot adds the kernel command line (`bootargs`) and other data to the device tree. When it does, about 25 bytes at the end of the area that holds the property names are corrupted (checked on 2026-12-19 by comparing the board's `/sys/firmware/fdt` with the build artifact).

At the first boot, this corruption removed the property `post-power-on-delay-ms`. As a result, the kernel no longer waited for the ESP32-C6 to start, and Wi-Fi did not work. As a workaround, the node [`zz-uboot-padding`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts#L318-L327), which has only property names that can be corrupted without any effect, was added at the end of the device tree. After this workaround, Wi-Fi worked. The cause on the U-Boot side was not investigated.

## Kernel configuration

[`llm630.config`](https://github.com/owhinata/llm630/blob/c6b692969975f65ac203866cc8c4742c37f9e3ae/kernel/6.18/llm630.config) has the options that are added to onekvm's `ax630c_nanokvm_pro_defconfig`.

| Option | Reason |
|---|---|
| Build in the command line (`CMDLINE_FORCE`) | The command line that U-Boot stores suppresses the console output |
| `blkdevparts` | The eMMC has no partition table ([Board overview](board.md)) |
| Build in the initramfs | `init` selects the root file system ([Boot flow](boot_flow.md)) |
| Watchdog, `panic=10`, panic on an Oops | To reset the board and switch to the stock system when a boot fails |
| `pstore` (`ramoops`) | To save the log of a failed boot |
| Disable virtualization | The ATF of this board hangs on a newer SMCCC call |
| Disable `/dev/mem` | See "Differences from the stock kernel" below |
| Wi-Fi, Bluetooth, USB gadget | For the ESP32-C6 and adb |
| cpufreq, devfreq, thermal | For [Thermal throttling](thermal.md) |
| Disable `AXERA_VPU` | The encoders use Axera's driver |

## Out-of-tree components

| Component | Description |
|---|---|
| ESP-Hosted-NG | Driver for the ESP32-C6. Built into the kernel. The driver does not accept firmware of a different version. The board's firmware is NG-1.0.3.0.2, so the source of the same version is used |
| [`0001`](https://github.com/owhinata/llm630/blob/4a4cd6aedd84af0d25cd3805dbcff18f94894e75/kernel/6.18/patches/0001-esp-hosted-ng-build-with-linux-6.18.patch) | Fixes to build ESP-Hosted-NG with 6.18 (arguments of cfg80211, names of the timer functions) |
| [`0002`](https://github.com/owhinata/llm630/blob/6ddaaaf91fe8084f0524c80a062f23f69ec20342/kernel/6.18/patches/0002-sdhci-cadence-count-sd-tuning-timeouts-separately.patch) | Fix for microSD tuning |
| `axera_osal/` | The OS abstraction layer (OSAL) between Axera's drivers and the kernel. Built as modules, separately from the kernel ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)) |

### Fix for microSD tuning

The SDR104 tuning of microSD has 40 steps. When a step times out, the tuning does not advance to the next step and runs the same step again. The original driver counted the timed-out tries as part of the 40. As a result, the tuning was cut off partway and the card could not be used. Patch `0002` counts the successful tries and the timed-out tries separately.

Measured on 2026-12-20. With a test module, the tuning succeeded 7 times out of 7. Each tuning had 1 to 43 timeouts. The kernel with the patch applied detected the card at all 4 boots.

## Differences from the stock kernel

- The **command line** is built into the kernel. U-Boot's command line is not used.
- The **root file system** is selected by `init` in the initramfs that is built into the kernel. If `/debian13/usr/lib/systemd/systemd` exists, it remounts the partition read-write and boots Debian. If not, it boots the stock system, still read-only.
- The **watchdog** resets the board if no process has opened `/dev/watchdog` about 5 minutes after boot (`watchdog.open_timeout=300`). On Debian, `systemd` opens `/dev/watchdog`.
- **`/dev/mem`** does not exist until `ax_osal` is loaded. The boot scripts of the stock system write to registers of the NPU and other blocks with `devmem`. On 6.18, the clocks of those blocks may be stopped, and a write in that state may hang the bus. For this reason, the kernel's `/dev/mem` is disabled.
- The **log** is saved in the same `ramoops` as with the stock kernel. After the other kernel has booted, it can be read in `/sys/fs/pstore` or `/var/lib/systemd/pstore`.
- The **stock drivers** (the `.ko` files in `/soc/ko/`) are for 4.19 only and cannot be loaded.

## Test results

| Date | Description | Result |
|---|---|---|
| 2026-12-19 | First boot (from slot B) | 2 CPU cores, eMMC (HS200, 175 MB/s), adb, I2C, the temperature sensor and `ramoops` worked. Wi-Fi did not work |
| 2026-12-19 | Second boot, after the device tree was fixed | Wi-Fi connected automatically. There were no kernel errors (such as an Oops) |
| 2026-12-20 | microSD | 600 MB written and read back, identical. Reads at 83 MB/s, writes at 58 MB/s |
| 2026-12-20 | Built with GCC 14.2 and booted from slot A | Wi-Fi, microSD, 4K H.264, camera_detect and npu_llm worked. The 270 tokens that npu_llm generated were identical to the result with the stock kernel |
| 2026-12-22 | Update to 6.18.70 | Wi-Fi, `/home` on the microSD, the 14 driver modules (`ax_osal` and Axera's 13) and thermal throttling worked. No more boot warnings than with 6.18.57. All 3 tests each of camera_detect and webrtc_detect passed |

On 6.18.70, the detection time including preprocessing for YOLO26s (640 × 640) was 25.0 to 25.1 ms, and the frame rate was 29.6 to 29.7 fps, with no dropped frames (25.3 ms on 6.18.57).

## Options considered

The following versions were examined as targets for the kernel update (December 2026, based on information in the public repositories).

| Version | Base | Notes |
|---|---|---|
| 5.15.73 | A branch of dianjixz/module_kit_linux, OpenIPC | There is an example of Axera's drivers working |
| **6.18 LTS** | kernel.org's stable release and onekvm/linux-6.18-ax620e | Used on an AX630C board (the NanoKVM Pro) |
| 7.1 | [GoogleBot42/open-nanokvm-pro](https://github.com/GoogleBot42/open-nanokvm-pro) | The port is documented in detail |
| 7.3 | [cocoa-xu/linux-ax620e](https://github.com/cocoa-xu/linux-ax620e) | Supports the AX620QE only. `kernel/7.3` in this repository does not use this tree |

6.18 was selected as the first target of the update (as of December 2026) because it is a long-term support (LTS) release and because there is an example of it working on the AX630C. With every version, the challenge is that the source of Axera's drivers is not public. This was solved by relinking the object files of the SDK ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)).

Linux 7.3 is built with `kernel/7.3` in this repository ([The Linux 7.3 kernel](kernel_7.3.md)). It applies the same setup as `kernel/6.18` to kernel.org's stable release `v7.3.10`. The boot was verified in slot A of the board on 2026-12-23. Of the 136 files that onekvm changes, 8 files conflicted with 7.3.10. `kernel/7.3/build.sh` applies the diff without those 8 files. Patch [`0003`](https://github.com/owhinata/llm630/blob/21890a3e09e7d752f15c908a0597d554f41cb2b5/kernel/7.3/patches/0003-onekvm-changes-that-conflict-with-linux-7.3.patch) adds the changes for 7.3 to 7 of them. The remaining file (`drivers/usb/dwc3/drd.c`) stays as it is in 7.3.10.

On 2026-12-24, the default kernel was changed to 7.3. `install.sh install`, `rootfs/build.sh` and the builds of the apps use the files of `kernel/7.3`. `kernel/6.18` remains and can be used with `./install.sh kernel 6.18`. The projected end of maintenance is December 2028 for 6.18 and October 2028 for 7.3 (checked on kernel.org on 2026-12-23).

## Unverified items

- Ethernet was verified only as far as the detection of the PHY. Communication over a connected cable was not tried.
- Bluetooth was verified only as far as the creation of `hci0`.
- Why U-Boot corrupts the end of the device tree.
- The automatic switch after a failed boot was measured with 6.18.57. It was not measured again with 6.18.70 ([Boot flow](boot_flow.md)).
- Whether a newer stable release of kernel.org conflicts with onekvm's changes when the kernel is updated to it. Up to 6.18.70, no conflicts have occurred.
