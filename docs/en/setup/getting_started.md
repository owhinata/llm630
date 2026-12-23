# Build and install

Build the Linux 7.3 kernel and the Debian 13 root file system on a computer, and install them on the board over USB (adb). The installation does not delete the stock system.

```mermaid
flowchart LR
  S["Get Axera's SDK"] --> K["kernel/7.3/build.sh"]
  K --> R["rootfs/build.sh"]
  R --> C["install.sh check"]
  C --> I["install.sh install"]
  I --> D["Debian 13 boots"]
```

## Requirements

- An M5Stack LLM630 Compute Kit. This procedure does not work on other boards.
- An x86-64 Linux computer (kernel 6.7 or later) with Docker, Git, curl, patch, Python 3 and adb installed. The compilers are either included in the containers or downloaded automatically.
- A USB-C cable. It connects the board's USB-C data port (OTG) to the computer.
- At least 4 GB of free space on the root file system of the board's eMMC.

## 1. Get the repository

```bash
git clone https://github.com/owhinata/llm630.git
cd llm630
```

From here on, run the commands for the computer in this directory (the root of the repository).

## 2. Get Axera's SDK

Download `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` from Axera's [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) and put it in `kernel/7.3/dl/` of the repository. The repository does not contain this directory, so create it first.

The build extracts the drivers and the libraries from this archive. Axera's files may not be redistributed, so the repository does not contain them.

## 3. Build

```bash
kernel/7.3/build.sh   # kernel, drivers and the SDK's libraries
rootfs/build.sh       # Debian with the drivers, GStreamer elements and ONNX Runtime
```

Both scripts run the build in Docker containers. They generate the build artifacts in `build/`.

The first run of `rootfs/build.sh` takes about 14 minutes longer because it builds ONNX Runtime; later runs take about 5 minutes (measured on 2026-12-23 on a computer with 16 cores; on 2026-12-24, a later run with the modules of 7.3 took 5 minutes 34 seconds).

| File | Contents |
|---|---|
| `build/kernel-7.3/kernel_signed.img` | Kernel |
| `build/kernel-7.3/dtb_signed.img` | Device tree |
| `build/rootfs/rootfs.tar` | Debian 13 |

`rootfs/build.sh` generates the SSH key pair `~/.ssh/llm630` if it does not exist, and registers its public key in Debian. To use another key, specify its public key file: `SSH_KEY=FILE.pub rootfs/build.sh`.

## 4. Install

Connect the board's USB-C data port (OTG) to the computer. Make sure that `adb devices` shows exactly one device.

```bash
./install.sh check      # shows the state of the board; changes nothing
./install.sh install    # about 3 minutes
```

!!! danger "This overwrites the kernel on the eMMC"
    Use it only on the LLM630 Compute Kit. Do not power off the board until it finishes.
    Before it writes, `install` shows what it will do and asks for confirmation. Type `yes` to continue.

Before it looks for the board, `install` checks that `build/rootfs/rootfs.tar` contains the modules of the kernel build that it writes (`build/kernel-7.3`). It checks that `rootfs.tar` can be read to its end, that the directory with the name of the kernel release (such as `7.3.10+`) has every module (`.ko`) of the build with the same content, and that `modules.dep` lists `ax_osal.ko`. If not, `install` exits without transferring anything to the board ([Troubleshooting](#troubleshooting)).

`install` performs the following steps in this order.

1. It backs up the 15 boot-related partitions to `backups/DATE/` on the computer. If Debian is running from slot A (an update), it also backs up the modules of the running kernel.
2. It unpacks Debian 13 into the directory `/debian13` of the stock root file system. If `/debian13` already exists, it renames that directory to `/debian13.old` and keeps it.
3. It copies the stock kernel and device tree from slot A to slot B, but only if the stock system is running from slot A (the first installation).
4. It writes the device tree and then the 7.3 kernel to slot A. After each write, it reads the data back and verifies the hash.
5. It reboots the board and waits until Debian has finished booting (`systemctl is-system-running --wait`).

| Item | Before installation (as shipped) | After installation |
|---|---|---|
| Slot A | Stock kernel (Linux 4.19) | Linux 7.3 |
| Slot B | Same contents as A | Stock kernel (Linux 4.19) |
| Root file system | Stock system (Ubuntu 22.04) | Stock system + `/debian13` (Debian 13) |

!!! warning "Keep the first backup"
    The first backup contains the stock kernel. You need it to restore the stock kernel, so do not delete it.

The stock system stays on the board after the installation. The stock kernel is in slot B. If the board is reset before 7.3 finishes booting, the stock system in slot B boots next ([Boot slots and recovery](boot_slots.md)).

On a board that already had this system installed, `./install.sh install` with 7.3.10 succeeded in 117 seconds (measured on 2026-12-24, 1 run). `install` from the stock system has not been verified with 7.3 (it was run with 6.18).

## 5. Verify the boot

When `install` ends with the message `installed`, Debian has finished booting.

```bash
adb shell          # run on the computer; logs in to the shell of the user debian
uname -r           # run in the board's shell; prints 7.3.10+
sudo boot-slot     # prints: running from A, ...
```

Next, connect to the board as described in [Connecting to the board](connections.md) and, if needed, set up [Wi-Fi and microSD](wifi_sd.md).

## Update the kernel and Debian

After you rebuild the kernel or Debian, install them with the same commands.

```bash
kernel/7.3/build.sh
rootfs/build.sh
./install.sh install
```

`rootfs.tar` contains the modules of one kernel only, the kernel that was built when `rootfs/build.sh` ran. To update from build artifacts made when 6.18 was the default kernel, put the archive of the SDK in `kernel/7.3/dl/` and run both `kernel/7.3/build.sh` and `rootfs/build.sh` again.

- The previous Debian installation stays as `/debian13.old`, one generation only.
- The new Debian takes over `/home`, the Wi-Fi settings and the SSH host keys. The update does not change the `/home` on the microSD card.
- Other changes to Debian (such as packages installed with `apt install`) are not carried over.

## Replace only the kernel

`./install.sh kernel VERSION` replaces only the kernel in slot A and keeps the installed Debian. `VERSION` is `6.18` or `7.3`. After `install`, the board runs 7.3. For the configuration of each kernel, see [The Linux 6.18 kernel](../technical/kernel_6.18.md) and [The Linux 7.3 kernel](../technical/kernel_7.3.md).

```bash
kernel/6.18/build.sh       # generates the build artifacts in build/kernel-6.18
./install.sh kernel 6.18   # replaces the kernel with Linux 6.18
./install.sh kernel 7.3    # goes back to Linux 7.3
```

!!! danger "This overwrites the kernel on the eMMC"
    Use it only on the LLM630 Compute Kit. Do not power off the board until it finishes.
    Before it writes, `kernel` shows what it will do and asks for confirmation. Type `yes` to continue.

It has two prerequisites.

- Debian is running from slot A. If the stock system is running, run `./install.sh install` first.
- The build artifacts of `kernel/VERSION/build.sh` exist (`kernel_signed.img`, `dtb_signed.img` and the modules in `build/kernel-VERSION`). `kernel/6.18/build.sh` reads the archive of Axera's SDK from `kernel/6.18/dl/`, so put the same archive as in `kernel/7.3/dl/` there, too.

`kernel` performs the following steps in this order.

1. It checks that slot B holds a kernel other than the one to be written.
2. It backs up two partitions, the device tree and the kernel of slot A, and the modules of the running kernel (`/lib/modules/RELEASE`) to `backups/DATE/` on the computer.
3. It transfers the device tree, the kernel and the modules in `build/kernel-VERSION` to the board and verifies their hashes. It unpacks the modules into a directory apart from the installed modules and runs `depmod` there. If anything fails up to this point, the installed modules and slot A are unchanged.
4. It puts the modules into `/lib/modules` of Debian. Modules of the same release are replaced, and the modules of other kernels stay.
5. It writes the device tree and then the kernel to slot A. After each write, it reads the data back and verifies the hash.
6. It reboots the board and waits until Debian has finished booting.

When it finishes, it prints `runs RELEASE; the kernel before is in BACKUP`. Running `./install.sh kernel 7.3` took 45 seconds and 43 seconds (measured on 2026-12-23, 2 runs, replacing 7.3.10 with 7.3.10). Replacing 7.3.10 with 6.18.70 (`./install.sh kernel 6.18`) took 43 seconds, and replacing 6.18.70 with 7.3.10 took 45 seconds (measured on the same day, 1 run each).

It differs from `install` as follows.

- `kernel` does not change slot B. In Debian, it changes only `/lib/modules`.
- A backup made by `kernel` contains `12-dtb.img`, `14-kernel.img` and `modules-RELEASE.tar` (the modules of the kernel before the write). A kernel must be used with the modules of the same build. When this backup is given to `restore`, it writes all three back.
- `install` always writes the kernel in `build/kernel-7.3` and replaces Debian with the contents of `rootfs.tar`. After `install`, the kernel is 7.3 again, and the modules added by `kernel` (such as the modules of 6.18) are not carried over.

## Restore the stock kernel

```bash
./install.sh restore backups/DATE
```

`restore` writes `12-dtb.img` and `14-kernel.img` (the device tree and the kernel of slot A) from the specified backup to slot A. A backup made by `install` or `backup` holds 15 partitions, and a backup made by `kernel` holds these two partitions. In both cases, `restore` uses only these two partitions. If the backup has `modules-RELEASE.tar` (the modules of the kernel, saved when Debian is running from slot A), `restore` also writes `/lib/modules/RELEASE` of Debian back. The files to write back are decided by the records in `SHA256SUMS` of the backup. If a recorded file is missing or its hash does not match, `restore` exits without writing anything.

The backup that contains the stock kernel is the first one. Run `restore` with the first backup and reboot the board, and the stock system boots.

`restore` does not restore slot B. It does not restore the root file system either, except for the modules above. `/debian13` and `/debian13.old` stay.

`./install.sh backup` only creates a backup. It does not overwrite the boot-related partitions.

## Troubleshooting

| Message from `install.sh` | Meaning and what to do |
|---|---|
| `connect one board with adb` | Make sure that `adb devices` shows exactly one device. |
| `this board has other partitions than the LLM630 Compute Kit` | The partition layout does not match that of the LLM630 Compute Kit. `install.sh` cannot be used on this board. |
| `does not have the modules of build/kernel-7.3 (7.3.10+): run rootfs/build.sh after kernel/7.3/build.sh` (after the path of `rootfs.tar`; the parentheses contain the release of the kernel that was built) | The modules in `build/rootfs/rootfs.tar` do not match the modules of the kernel build that `install` writes (`build/kernel-7.3`). A `rootfs.tar` built when 6.18 was the default kernel, or built before the kernel was built again, gives this message. Nothing was transferred to the board. Run `rootfs/build.sh` again (first `kernel/7.3/build.sh` if the kernel is not built). |
| `is not a complete tar file: run rootfs/build.sh` (after the path of `rootfs.tar`) | `build/rootfs/rootfs.tar` cannot be read to its end. The build may have stopped before it finished, or the file may be damaged. Nothing was transferred to the board. Run `rootfs/build.sh` again. |
| `less than 4 GB free` | The root file system partition of the eMMC needs at least 4 GB of free space. |
| `slot A was changed since the start: restart the board first` | The board has not been rebooted since slot A was written. Reboot it and run the command again. |
| `the stock system started instead` | The kernel in slot A (6.18 or 7.3) failed to boot, and the stock system booted. The log of the failed boot is in `/sys/fs/pstore` or `/var/lib/systemd/pstore` of the stock system. |
| `this needs our Debian, running from slot A; see: ./install.sh install` | `kernel` was run, but Debian is not running from slot A. Run `./install.sh install` first. |
| `usage: ./install.sh kernel VERSION, after kernel/VERSION/build.sh` | The version is missing, or `build/kernel-VERSION` does not contain `kernel_signed.img` and `dtb_signed.img`. Run `kernel/VERSION/build.sh`. |
| `the modules of RELEASE are not complete; those on the board are as before` | The transfer, the unpacking or `depmod` of the modules failed. The installed modules and slot A are unchanged. Run the command again. |
| `the backup has lost FILE`, `SHA256SUMS of the backup does not name FILE`, `the backup is damaged` | The files of the backup given to `restore` do not match the records in `SHA256SUMS`: a file is missing, there are modules without a record, or the content is damaged. Nothing was written to the board. Specify another backup. |
| `no modules in build/kernel-VERSION` | `build/kernel-VERSION` does not contain the build artifacts of the modules. Run `kernel/VERSION/build.sh`. |
