# Board overview

This page describes the hardware of the M5Stack LLM630 Compute Kit, the layout of its memory and eMMC, and the status of each feature on Linux 7.3 and 6.18. The camera, the NPU, the encoders, Wi-Fi, microSD and USB work on 7.3 and 6.18. Ethernet, Bluetooth, audio and the video decoder are untested. Display output is not supported.

```mermaid
flowchart LR
  subgraph SOC["Axera AX630C"]
    direction TB
    CPU["CPU<br>Cortex-A53 x 2"]
    NPU["NPU"]
    ISP["ISP, VPP, TDP"]
    ENC["H.264 / H.265 / JPEG<br>encoders"]
  end
  CAM["Camera<br>SC850SL (MIPI CSI)"] --> SOC
  RAM["LPDDR4<br>4 GiB"] --- SOC
  EMMC["eMMC"] --- SOC
  SD["microSD"] --- SOC
  SOC --- WIFI["ESP32-C6 (SDIO)<br>Wi-Fi, Bluetooth"]
  SOC --- ETH["Ethernet<br>JL2101 (RGMII)"]
  SOC --- OTG["USB-C (data, OTG)<br>adb"]
  SOC --- UART["USB-C (USB-to-serial converter)<br>serial console"]
```

## Hardware

| Item | Description | Source |
|---|---|---|
| SoC | Axera AX630C (AX620E family). 2 Cortex-A53 cores, up to 1.2 GHz | Measured, device tree |
| Memory | LPDDR4, 4 GiB | Device tree |
| eMMC | About 29 GiB in total across the partitions | Measured |
| microSD | 1 slot | Product page, measured |
| Wi-Fi, Bluetooth | ESP32-C6. Connected to the SoC over SDIO. Supports 2.4 GHz only. An external antenna (SMA) is included | Product page, measured |
| Ethernet | The PHY is a JL2101; the interface is RGMII | Product page, device tree |
| USB | 2 USB-C ports. One is the data port (OTG); the other is connected to a USB-to-serial converter (CH9102F) | Product page |
| Camera | MIPI CSI connector. This repository uses the SC850SL sensor | Product page, measured |
| LED | 2 (`boot`, `running`) | Device tree |
| Temperature sensor | 1, inside the SoC | Measured |

"Product page" refers to [M5Stack's product page](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit), and "device tree" to [`m5stack-llm630-compute-kit.dts`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts). "Measured" means verified on this board between 2026-12-19 and 2026-12-22.

## Memory map

Linux and Axera's drivers share the 4 GiB of memory. The split is the same as with the stock kernel.

| Range | Size | Used for |
|---|---|---|
| From `0x40000000` | 1536 MiB | Linux, except the areas that ATF and OP-TEE use |
| From `0xA0000000` | 2560 MiB | Axera's drivers (CMM). Holds camera frames and models |

Linux can use 1.5 GiB of memory. Camera frames, the encoder's input and the NPU's models are placed in the CMM region ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)).

Source: [the `memory` node of the device tree](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts#L39-L50)

## eMMC partitions

The eMMC has no partition table (such as GPT). The `blkdevparts` parameter on the kernel command line defines the partitions. The kernel in slot A (7.3 and 6.18) also has the same partition definition [built into its command line](https://github.com/owhinata/llm630/blob/c6b692969975f65ac203866cc8c4742c37f9e3ae/kernel/6.18/llm630.config#L12).

!!! warning "Do not repartition the eMMC"
    A partition table is written to the beginning of the eMMC. The beginning of the eMMC is the `spl` partition. Writing a partition table to `/dev/mmcblk0` can therefore make the board unbootable.

| Number | Name | Size | Contents |
|---|---|---|---|
| 1 | `spl` | 768 KiB | First boot loader (SPL) |
| 2 | `ddrinit` | 512 KiB | Memory initialization |
| 3, 4 | `atf`, `atf_b` | 256 KiB each | Arm Trusted Firmware |
| 5, 6 | `uboot`, `uboot_b` | 1536 KiB each | U-Boot |
| 7 | `env` | 1 MiB | U-Boot environment variables |
| 8, 9 | `logo`, `logo_b` | 6 MiB each | Boot logo |
| 10, 11 | `optee`, `optee_b` | 1 MiB each | OP-TEE |
| 12, 13 | `dtb`, `dtb_b` | 1 MiB each | Device tree (slots A, B) |
| 14, 15 | `kernel`, `kernel_b` | 256 MiB each | Kernel (slots A, B) |
| 16 | `rootfs` | 28.5 GiB | Root file system (ext4) |

- The "Contents" of `ddrinit` and `logo` are guesses from the names.
- On the board as shipped, every partition with `_b` in its name had the same contents as the partition without `_b` (checked on 2026-12-19).
- `spl`, `ddrinit`, `env` and `rootfs` have no spare partition.
- `rootfs` is shared by the 2 slots. After the [installation](../setup/getting_started.md), it holds both the stock system and Debian 13, which is installed in `/debian13`.

After the installation, the contents are as follows. [Boot flow](boot_flow.md) explains how the boot slot is selected.

| Partition | Contents |
|---|---|
| `dtb`, `kernel` (slot A) | Linux 7.3 |
| `dtb_b`, `kernel_b` (slot B) | Stock Linux 4.19 |
| `rootfs` | Stock Ubuntu 22.04, and Debian 13 in `/debian13` |

## Status on Linux 6.18

The default kernel is Linux 7.3. The tables in this section are the results measured on 6.18. On 7.3.10, the eMMC, microSD, adb, Wi-Fi, the camera, the NPU, the H.264 and JPEG encoders and the frequency limits by temperature were verified (2026-12-23, 2026-12-24). See [The Linux 7.3 kernel](kernel_7.3.md#test-results) for the results. The read and write speeds and the Wi-Fi transfer speeds in the table were not measured on 7.3. H.265 encoding was not verified on 7.3.

### Supported and tested features

| Feature | What was verified |
|---|---|
| CPU | Both cores work |
| eMMC | HS200. Reads at 175 MB/s (2026-12-19) |
| microSD | SDR104. Reads at 83 MB/s, writes at 58 MB/s. 600 MB written and read back, identical (2026-12-20) |
| USB (data) | adb |
| Serial console | 115200 bps |
| Wi-Fi | 2.4 GHz. In a 20 MB transfer, about 1.6 MB/s from the board to the computer and about 2.4 MB/s from the computer to the board (2026-12-19) |
| I2C, temperature sensor, watchdog | Work |
| Camera, ISP | SC850SL at 3840 × 2160, 30 fps |
| NPU | Same output as with the stock kernel |
| H.264, H.265 and JPEG encoders | Encode 4K H.264 and H.265 at 30 fps |
| Image scaling, colour conversion (VPP, TDP) | Work |

The camera, the NPU and the encoders use Axera's drivers, [relinked](axera_osal.md) for 6.18. Using microSD required a [fix](kernel_6.18.md) to the driver.

### Untested features

| Feature | Status |
|---|---|
| Ethernet | The PHY is detected. Communication over a connected cable was not tried |
| Bluetooth | `hci0` is created. Communication was not tried |
| Audio | The driver (`ax_audio`) loads. Not used |
| Video decoder | The driver (`ax_vdec`) loads. Not used |
| LED | The device tree has the settings. Whether the LEDs light was not recorded |

### Unsupported features

- **Display output**: Axera's display driver (`ax_vo`) loads, but the device tree has no node for it, and neither `/dev/dri` nor `/dev/fb*` is created. The reason is that Axera's DRM driver exists only in the 4.19 kernel.
- **StackFlow**: M5Stack's LLM service does not work on Debian. Use it on the stock system.

## Stock software

This is the system installed on the board as shipped. It was examined on 2026-12-19 on a board in its factory state. It remains in slot B and in the root file system after this system is installed.

| Item | Description |
|---|---|
| Kernel | Linux 4.19.125 (built 2025-03-26, GCC 10.3) |
| OS | Ubuntu 22.04.5, glibc 2.35, Python 3.10.12 |
| Drivers | `ax_*.ko` in `/soc/ko/`. For 4.19.125 only; the source is not public |
| Axera SDK libraries | `/opt/lib`. Version V2.0.0_P7, older than the V3.0.0 used on Debian |
| Apps | M5Stack's StackFlow. The models are in `/opt/m5stack/data` |

- On the stock system, both `adb shell` and SSH log in as root ([Connecting to the board](../setup/connections.md)).
- Without Debian in `/debian13` (`/debian13/usr/lib/systemd/systemd`), the kernel in slot A boots the stock system read-only. The stock drivers, however, cannot be loaded on 7.3 or 6.18.
- The stock kernel [can be rebuilt and reproduced from source](boot_flow.md).

## Unverified items

- Whether `atf_b`, `uboot_b`, `logo_b` and `optee_b` are used when the board boots from slot B. Only the switching of `dtb` and `kernel` between the slots was verified.
- Whether Ethernet, Bluetooth, audio, the video decoder and the LEDs work (see the table above).
- Why the Wi-Fi received signal strength is low, around -55 dBm, even with an access point right next to the board.
