# Boot flow

This page explains what happens from power-on until Debian has booted, how boot slot A or B is selected, and how the board recovers from a failed boot. The first boot loader (SPL) selects the boot slot by reading one register of the SoC. Debian sets the boot-success flag at the end of its boot process. If the board is reset before this flag is set, the SPL switches to the other slot at the next boot.

For the operating procedures (checking and switching the boot slot, reading the log of a failed boot, restoring the stock kernel), see [Boot slots and recovery](../setup/boot_slots.md). This page explains the mechanism behind them.

```mermaid
flowchart TB
  ROM["ROM"] --> SPL["SPL<br>selects the boot slot"]
  SPL --> FW["ATF, OP-TEE, U-Boot"]
  FW -- "Slot A" --> KA["Loads dtb, kernel<br>Linux 7.3"]
  FW -- "Slot B" --> KB["Loads dtb_b, kernel_b<br>stock Linux 4.19"]
  KA --> INIT["init in the initramfs<br>mounts the rootfs partition"]
  INIT -- "systemd exists in /debian13" --> DEB["Debian 13 (systemd)"]
  INIT -- "no systemd in /debian13" --> STK2["Stock system<br>read-only"]
  DEB --> GOOD["boot-good.service<br>sets the boot-success flag"]
  KB --> STK["Stock system<br>sets the slot selection bits to A"]
```

## Boot sequence

1. **ROM, SPL**: The SoC's ROM loads the SPL from the `spl` partition of the eMMC. The SPL selects the boot slot.
2. **ATF, OP-TEE, U-Boot**: These 3 run after the SPL.
3. **U-Boot**: It loads the `dtb` and `kernel` partitions for slot A, or `dtb_b` and `kernel_b` for slot B. It verifies the headers, decompresses the images and boots the kernel. U-Boot saves the selected slot in the environment variable `bootsystem`.
4. **Kernel**: The kernel in slot A (7.3; the same applies to 6.18) boots with its [built-in command line](kernel_6.18.md). `init`, a program in the initramfs that is built into the kernel, selects the root file system.
5. **init**: It mounts the `rootfs` partition. If Debian is in `/debian13`, it makes `/debian13` the root file system and starts `systemd`.
6. **Debian**: `systemd` loads the drivers and opens `/dev/watchdog`. At the end, `boot-good.service` sets the boot-success flag.

Booting took about 20 seconds in a measurement with Linux 6.18 in December 2026, and 18.3 seconds with Linux 7.3.10 on 2026-12-24 (`systemd-analyze`).

## Boot slot selection

The information used to select the boot slot is in one register of the SoC. The register keeps its value across a reset and loses it when the power is switched off. [`boot-slot`](https://github.com/owhinata/llm630/blob/9974aeb2fad14b09d38c1cff1c8d6eb253037b38/rootfs/files/usr/local/sbin/boot-slot) on Debian reads and writes this register.

| Bit (value) | Meaning |
|---|---|
| `0x04` | Slot selection bit "A next": boot A next |
| `0x08` | Slot selection bit "B next": boot B next |
| `0x10` | Boot-success flag of A: indicates that A can be booted |
| `0x20` | Boot-success flag of B: indicates that B can be booted |

The SPL selects the boot slot as follows.

```mermaid
flowchart TB
  S["The SPL reads the register"] --> Q1{"Neither 'A next' nor 'B next' is set"}
  Q1 -- "Yes (right after power-on)" --> A["Slot A"]
  Q1 -- "No" --> Q2{"The boot-success flag of<br>the selected slot is set"}
  Q2 -- "Yes" --> SAME["Clears that flag and<br>boots the same slot"]
  Q2 -- "No" --> OTHER["Switches to<br>the other slot"]
```

The SPL boots the slot only **after it clears** the boot-success flag. Unless the booted system sets the flag again, the SPL switches to the other slot at the next reset.

| Operation | Write to the register |
|---|---|
| `boot-slot good` (run by `boot-good.service`) | Sets the boot-success flag of the current slot |
| `boot-slot B` | Sets "B next" and the boot-success flag of B, and clears "A next" |
| `boot-slot A` | Sets "A next" and the boot-success flag of A, and clears "B next" |

[`boot-good.service`](https://github.com/owhinata/llm630/blob/9974aeb2fad14b09d38c1cff1c8d6eb253037b38/rootfs/files/etc/systemd/system/boot-good.service) runs after the drivers are loaded and after SSH, adb and NetworkManager. A boot that does not get this far is treated as failed.

### Behaviour of the stock system

The stock system sets the slot selection bits to A at every boot (`/soc/scripts/S99checkboot systemA`). Therefore, even when the stock system is booted from slot B, the next reboot boots slot A.

Because of this behaviour, the register value does not identify the current boot slot while the stock system is running. On the stock system, `install.sh` [determines](https://github.com/owhinata/llm630/blob/25b60ea59b99c1c86ab706c6862d9c03cbccc796/install.sh#L100-L109) the current boot slot from U-Boot's environment variable `bootsystem`.

According to the U-Boot source ([dianjixz/module_kit_uboot](https://github.com/dianjixz/module_kit_uboot)), U-Boot sets `bootsystem` from the value of this register. Changing the environment variable does not switch the boot slot.

## Behaviour when a boot fails

Measured on 2026-12-20 with 6.18 written to slot A and the stock kernel written to slot B (the kernel was 6.18.57).

| Operation or event | Behaviour | Result |
|---|---|---|
| The kernel panics before the boot-success flag is set | The kernel resets the board after 10 seconds (`panic=10`) | The stock system became reachable after 26 seconds |
| The kernel hangs before the boot-success flag is set | The watchdog resets the board | The stock system became reachable after 44 seconds |
| Reboot after `sudo boot-slot B` | The SPL selects B | The stock system booted |
| Reboot from the stock system | The SPL selects A | Debian booted |
| Power off and on again | The register value is lost | Debian booted |

The kernel panic and the hang were caused by loading a test kernel module, with `boot-good.service` disabled so that the boot-success flag was not set.

On 2026-12-19, 6.18 was tried by booting it from slot B. At that time no process opened `/dev/watchdog`, so the watchdog reset the board about 5 minutes after boot, and the board switched to slot A.

If `init` exits with an error (for example, when it cannot mount the partition), the kernel panics, and the path is the same as in row 1 of the table above. This behaviour was read from the code; it was not measured.

On 2026-12-23, the first boot of Linux 7.3.10, which `./install.sh kernel 7.3` had written to slot A, failed before the boot-success flag was set. While the modules were being loaded, the interrupt handler of `ax_venc` was called repeatedly, and the board was reset. At the next boot, the SPL switched to slot B, and the stock system booted. The stock system became reachable 1 minute 9 seconds after the command was started (this includes the time for the backup and the writing). The console log of the failed boot was in `/var/lib/systemd/pstore/console-ramoops-0` on the stock system, and `/sys/fs/pstore` was empty. After `ax_venc` and `ax_jenc` were configured not to be loaded, a reboot from the stock system booted 7.3.10 from slot A. The cause of the reset (whether it was the watchdog) is unverified.

## Image format

Compressed and signed images are written to the `kernel` and `dtb` partitions. The board does not boot if `Image` or a `.dtb` is written as is.

| Part | Contents |
|---|---|
| Header (1024 bytes) | Magic number `0x55543322`, size and checksum of the body, RSA-2048 signature and so on |
| Body | `Image` or the DTB, compressed with `ax_gzip -9` |

In the 6.18.70 build, the 13.8 MB `Image` became 6.4 MB, and the 29 KB DTB became 9 KB.

- `build.sh sign` creates the images ([7.3](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/build.sh#L53-L62), [6.18](https://github.com/owhinata/llm630/blob/2310fe161fab111f058e3df9bdacf9067b7ccb1d/kernel/6.18/build.sh#L48-L57), [4.19](https://github.com/owhinata/llm630/blob/a9d50d9e4601a9c758a13028c6d91fe1258296a4/kernel/4.19/build.sh#L42-L50)). The compression program `ax_gzip`, the signing script and the test key are the ones that M5Stack publishes in [dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux).
- Before it writes, `install.sh` checks the magic number and [does not write](https://github.com/owhinata/llm630/blob/25b60ea59b99c1c86ab706c6862d9c03cbccc796/install.sh#L66-L71) a file that is not in this format.
- According to the U-Boot source, U-Boot always verifies the checksum in the header, and verifies the signature only when secure boot is enabled.

## Reproducing the stock kernel

Before 6.18 was written to the board, the stock 4.19.125 kernel was rebuilt from source to verify the build method and the image format. The procedure is in `kernel/4.19/build.sh`. You do not need it if you only use this system.

The inputs are kernel.org's 4.19.125, M5Stack's patches ([dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux) at `071d313`) and Arm's GCC 10.3-2021.07. On 2026-12-19, the result was compared with the contents of the board (built 2025-03-26).

| Compared item | Result |
|---|---|
| `.config` | Identical to the board's `/proc/config.gz` |
| `Image` | Identical except for the build ID, when the build user name, host name and date are set to the same values |
| Device tree | Identical to the `dtb` partition |
| Compressed and signed images | Byte-for-byte identical to the partition contents, when created from the board's `Image` and DTB |
| Modules | The same 35. `esp32_sdio.ko` and `dtbocfg.ko` are separate builds and were not compared |
| Symbols referenced by the stock drivers (`/soc/ko/*.ko`) | All 420 exist |

- The compiler needs the `-mcpu=cortex-a53` option. Buildroot's compiler wrapper adds this option, and it is not in the kernel's Makefile. A build without it produced a kernel that was 128 KB smaller.
- The rebuilt kernel was written to `kernel_b` and booted from slot B (2026-12-19). Wi-Fi, the 29 loaded modules and an NPU model worked in the same way as with the stock kernel.

## How Debian boots

The eMMC cannot be repartitioned, so Debian is installed not in a partition of its own but in the directory `/debian13` of the `rootfs` partition. The stock system stays in the same partition unchanged.

The kernel in slot A (7.3; the same applies to 6.18) has one program, [`init`](https://github.com/owhinata/llm630/blob/2310fe161fab111f058e3df9bdacf9067b7ccb1d/kernel/6.18/initramfs/init.c), built in as its initramfs. The link points to the file in `kernel/6.18`; the file in `kernel/7.3` has the same contents. `init` does the following in order.

1. It waits for `/dev/mmcblk0p16` to appear (up to 20 seconds) and mounts it read-only.
2. If `/debian13/usr/lib/systemd/systemd` exists, it remounts the partition read-write and makes `/debian13` the root file system.
3. If not, it makes the root directory of the partition (the stock system) the root file system, still read-only.
4. It executes `/sbin/init`.

`init` writes which one it selected to the kernel log. The stock kernel (slot B) uses the root directory of the partition as the root file system, as before. The stock system therefore boots even when `/debian13` exists.

## Safety measures

- **The stock kernel stays in slot B**: In the first installation, where the stock system is running from slot A, `install.sh` copies the kernel and the device tree from slot A to slot B before it writes to slot A. Otherwise (for example, when it updates Debian), it [checks](https://github.com/owhinata/llm630/blob/25b60ea59b99c1c86ab706c6862d9c03cbccc796/install.sh#L202-L208) the kernel partition of slot B before it writes to slot A. It checks 2 things: that the partition has an image header (magic number), and that its contents are not the same as the kernel image that it is about to write. It does not check that the kernel is the stock one (a kernel from another build also passes). `install.sh kernel` makes the same check before it writes to slot A.
- **Backup and verification**: Before it writes, `install.sh install` backs up the 15 boot-related partitions to the computer, and `install.sh kernel` backs up the 2 partitions `dtb` and `kernel` of slot A. When Debian is running from slot A, they also back up the modules of the running kernel, because a kernel must be used with the modules of the same build. After it writes, it reads the partitions back and verifies the hashes.
- **The boot-success flag is set at the end of the boot process**: If the board is reset before the boot is complete, the board switches to the stock system at the next boot.
- **Watchdog**: The kernel resets the board if no process has opened `/dev/watchdog` about 5 minutes after boot. On Debian, `systemd` opens `/dev/watchdog`. It is [configured](https://github.com/owhinata/llm630/blob/4b595862fa4e460ab3724305b320ac6eacd7c754/rootfs/files/etc/systemd/system.conf.d/watchdog.conf) so that the board is reset in 30 seconds when `systemd` hangs.
- **Log retention**: The kernel in slot A (7.3; the same applies to 6.18) saves its console log in the same memory area as the stock kernel (`ramoops`). The system that runs after the switch can read the log of the failed boot. After the failed boot of 7.3.10 on 2026-12-23, the log had been moved to `/var/lib/systemd/pstore` on the stock system.

The boot slots can recover only from problems with the kernel and the device tree. `spl`, `ddrinit`, `env` and `rootfs` have no spare partition. The stock system and Debian are in the same `rootfs` partition, so if this partition is damaged, neither boots.

## Unverified items

- The automatic switch was measured with a deliberately caused kernel panic and hang only on 2026-12-20 with 6.18.57. On 2026-12-23, the automatic switch worked after the failed boot of 7.3.10, but the measurement was not repeated under the same conditions.
- The behaviour when an image with a mismatched checksum is written.
- The behaviour when the first boot right after power-on (with no information set in the register) fails. It was not recorded separately from the measurements in the table above.
- The case where a kernel panic or a hang resets the board after Debian has set the boot-success flag. The selection logic of the SPL boots from A again, but this was not measured.
- The case where Debian, after it has set the boot-success flag, keeps running but becomes unusable. No reset occurs, so the board does not switch automatically.
- Whether secure boot is enabled on this board. Images signed with the published test key boot.
- Whether `atf_b`, `uboot_b` and `optee_b` are used when the board boots from slot B.
