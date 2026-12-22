# Build and install

Build the kernel and Debian 13 on a computer and put them on the board over USB. The stock system is not deleted; it stays.

```mermaid
flowchart LR
  S["Get Axera's SDK"] --> K["kernel/6.18/build.sh"]
  K --> R["rootfs/build.sh"]
  R --> C["install.sh check"]
  C --> I["install.sh install"]
  I --> D["Debian 13 starts"]
```

## What you need

- An M5Stack LLM630 Compute Kit. This does not work on other boards.
- An x86-64 computer with Linux 6.7 or later and with Docker, Git, curl, patch, Python 3 and adb installed. The compilers are in containers or are downloaded automatically.
- A USB-C cable. It connects the board's port for data (OTG) to the computer.
- At least 4 GB free on the board's eMMC.

## 1. Get Axera's SDK

Get `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` from Axera's [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) and put it in `kernel/6.18/dl/` of the repository.

The drivers and the libraries are taken out of this file. Axera's files may not be redistributed, so they are not in the repository.

## 2. Build

```bash
kernel/6.18/build.sh   # kernel, drivers and the SDK's libraries
rootfs/build.sh        # Debian with the drivers and GStreamer elements (about 5 minutes)
```

Both run in Docker. The results are in `build/`.

| File | Contents |
|---|---|
| `build/kernel-6.18/kernel_signed.img` | Kernel |
| `build/kernel-6.18/dtb_signed.img` | Device tree |
| `build/rootfs/rootfs.tar` | Debian 13 |

`rootfs/build.sh` makes the SSH key `~/.ssh/llm630` when it does not exist, and puts its public key into Debian. To use another key, run `SSH_KEY=FILE.pub rootfs/build.sh`.

## 3. Install

Connect the board's USB-C port for data (OTG) to the computer. Make sure that `adb devices` shows exactly one device.

```bash
./install.sh check      # shows the state of the board; changes nothing
./install.sh install    # about 3 minutes
```

!!! danger "This replaces the kernel on the eMMC"
    Use it only on the LLM630 Compute Kit. Do not switch the board off until it is done.
    Before it writes, it shows what it will do and asks for confirmation. Type `yes` to go on.

`install` does the following.

1. It saves the boot partitions (15 of them) in `backups/DATE/` on the computer.
2. It copies the stock kernel and device tree from slot A to slot B (when you install from the stock system).
3. It unpacks Debian to the directory `/debian13` of the stock root file system.
4. It writes the 6.18 kernel and device tree to slot A, and reads them back to check them.
5. It restarts the board and waits until Debian has started completely.

| | Before the installation (as shipped) | After the installation |
|---|---|---|
| Slot A | Stock kernel 4.19 | Linux 6.18 |
| Slot B | Same contents as A | Stock kernel 4.19 |
| Root file system | Stock (Ubuntu 22.04) | Stock + `/debian13` (Debian 13) |

!!! warning "Keep the first backup"
    The first backup has the stock kernel. You need it to restore, so do not delete it.

The stock system stays. The stock kernel goes to slot B, and starts by itself when the new system does not ([Boot slots and recovery](boot_slots.md)).

## 4. Check the start

When `install` ends with the message `installed`, Debian is running.

```bash
adb shell          # shell of the user debian
uname -r           # 6.18.70+
sudo boot-slot     # running from A, ...
```

Next, set up [Connecting to the board](connections.md) and [Wi-Fi and microSD](wifi_sd.md).

## Update

Use the same commands also after you rebuild the kernel or Debian.

```bash
kernel/6.18/build.sh
rootfs/build.sh
./install.sh install
```

- The Debian before stays as `/debian13.old`, one generation only.
- `/home`, the Wi-Fi settings and the SSH host keys are kept. The `/home` on the microSD card is not touched.
- Other changes to Debian (such as packages installed with `apt install`) are not kept.

## Restore

```bash
./install.sh restore backups/DATE
```

This writes the kernel and device tree of the backup to slot A. After a restart, the board is as before, except that `/debian13` stays.

`./install.sh backup` only makes a backup and overwrites nothing.

## Troubleshooting

| What `install.sh` shows | Meaning and what to do |
|---|---|
| `connect one board with adb` | Make `adb devices` show exactly one device. |
| `this board has other partitions than the LLM630 Compute Kit` | The partition layout is different. This is not the LLM630 Compute Kit, so it cannot be used. |
| `less than 4 GB free` | The root file system partition of the eMMC needs at least 4 GB free. |
| `slot A was changed since the start: restart the board first` | The board has not been restarted since a write. Restart it and try again. |
| `the stock system started instead` | 6.18 could not start, and the stock system started. The log of the failed start is in `/sys/fs/pstore`. |
