# The Debian root file system

The system that the kernel in slot A (Linux 7.3 by default) boots is a Debian 13 built by this repository from only the packages that are needed. It is located in the directory `/debian13`, in the same partition as the stock system (Ubuntu 22.04). The stock system is not deleted, so when the kernel in slot A cannot boot, the stock system can boot as it is. This page explains why Debian was selected, where it is located, how it is built and what it contains.

The installation steps are in [Build and install](../setup/getting_started.md).

## Candidates and selection

There are two principles: install only the libraries that are needed, and build apps as GStreamer pipelines.

On 2026-12-20, we compared the versions of the candidates in the package lists of each distributor.

| Candidate | GStreamer | glibc | GCC | Python |
|---|---|---|---|---|
| Debian 13 (trixie) | 1.26.2 | 2.41 | 14.2 | 3.13 |
| Ubuntu 26.04 LTS | 1.28.2 | 2.43 | 15.2 | 3.14 |
| Buildroot 2026.11 | Unverified | Selectable | Selectable | Unverified |

From these, we selected Debian 13. Before and after the selection, we verified the following.

- The 74 libraries of Axera's SDK require glibc 2.29 at most. These libraries work with the glibc 2.41 of Debian 13 (verified on 2026-12-20 with the camera, the NPU, H.264 and JPEG).
- Apps built with GCC 14 work with the SDK's libraries.
- The required disk space, as calculated by `apt`, is as follows (arm64, without recommended packages).

| What is installed | Total |
|---|---|
| The base system | 176 MB |
| + GStreamer (base, good) | 295 MB |
| + GStreamer (bad) | 774 MB |
| + Python | 839 MB |

## Location and boot

```mermaid
flowchart LR
  KA["Slot A<br>Linux 7.3 and the init<br>program inside it"]
  KB["Slot B<br>Stock Linux 4.19"]
  subgraph P16["Root file system partition of the eMMC mmcblk0p16"]
    direction TB
    DEB["/debian13<br>Debian 13"]
    OLD["/debian13.old<br>The previous Debian installation"]
    STOCK["Stock system<br>Ubuntu 22.04, root of the partition"]
  end
  SD["microSD<br>ext4 with the label home"]
  KA -- "when systemd exists in /debian13" --> DEB
  KA -- "when it does not, read-only" --> STOCK
  KB --> STOCK
  DEB -- "mounted as /home" --> SD
```

- There is one root file system partition, and the two slots share it. Debian does not require repartitioning.
- The `init` program of the initramfs built into the 7.3 kernel ([init.c](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/initramfs/init.c)) selects the system to boot. The 6.18 kernel also contains an `init` with the same content. `init` mounts the partition read-only. If `/debian13` contains systemd, `init` remounts the partition read-write and makes `/debian13` the root. If not, it boots the stock system, still read-only.
- If `init` fails, the kernel panics, and the board boots again from [the other slot](../setup/boot_slots.md). The reason for the failure is recorded in the kernel log.
- The stock kernel (slot B) boots the stock system as before. From the stock system, `/debian13` appears as an ordinary directory.

!!! warning "The two systems are in the same partition"
    If the partition itself is damaged, neither Debian nor the stock system boots. The boot slots can recover only from problems with the kernel and the device tree.

## Build process

```bash
kernel/7.3/build.sh    # run once first: the drivers and the SDK's libraries
rootfs/build.sh        # about 5 minutes from the second run. The build output is build/rootfs/rootfs.tar
```

The first run of `rootfs/build.sh` also builds ONNX Runtime. In the measurement of 2026-12-23, on a computer with 16 cores (6 parallel jobs), this build took about 14 minutes (837 seconds, not including the download of the source). A later run on the same day took 270 seconds.

```mermaid
flowchart LR
  K["Build output of kernel/7.3/build.sh<br>Modules, the SDK's libraries"] --> ADD["Collects the files that are not<br>from Debian packages"]
  F["rootfs/files/<br>Configuration files"] --> ADD
  G["rootfs/gst_axera/<br>GStreamer elements"] --> ADD
  O["rootfs/onnxruntime/<br>ONNX Runtime, onnxruntime_perf_test"] --> ADD
  KEY["SSH public key"] --> ADD
  ADD --> MM["mmdebstrap<br>Builds Debian in a Docker container"]
  PK["rootfs/packages<br>List of packages"] --> MM
  MM --> TAR["build/rootfs/rootfs.tar"]
  TAR --> INS["install.sh<br>Unpacks it to /debian13 on the board"]
```

[rootfs/build.sh](https://github.com/owhinata/llm630/blob/d700a411a7aafb3cab60233731c6f47cc05adb9f/rootfs/build.sh) does the following in order.

1. It collects the files that are not part of Debian packages: the configuration files in `rootfs/files/`, the 7.3 modules, the SDK's libraries (placed in `/opt/axera/lib`), the built GStreamer elements ([GStreamer element internals](gstreamer_elements.md)), the built [ONNX Runtime](#onnx-runtime) and the SSH public key.
2. In a Docker container, `mmdebstrap` builds a Debian for arm64. It installs only the packages in [rootfs/packages](https://github.com/owhinata/llm630/blob/d56468ff96a8d10da010d755ca433b9620d23973/rootfs/packages) and their dependencies. It does not install recommended packages.
3. It unpacks the collected files and regenerates the module dependencies (`depmod`) and the library cache (`ldconfig`). It locks root and creates the group `axera` and the user `debian`. It deletes the SSH host keys.
4. It writes the build output to `rootfs.tar` and the list of installed packages to `packages.txt`.

- The arm64 programs run in QEMU inside the container. QEMU is registered (binfmt_misc) only inside the container, and nothing is registered on the computer. This method uses a feature of Linux 6.7 and later, so the computer needs a kernel of version 6.7 or later.
- The image of this container is also used to cross-compile the apps, so that they are built with the same versions of the compiler and the libraries as on the board ([Build and run an app](../development/app_basics.md)).
- `rootfs.tar` contains the modules of only one kernel (7.3). Before it writes anything, `install.sh install` verifies that the modules in `rootfs.tar` match the modules of the kernel build that it writes (`build/kernel-7.3`). If they do not, `install.sh` exits without writing anything. Run `rootfs/build.sh` again after `kernel/7.3/build.sh`.
- The GStreamer elements are built with the headers and libraries of the SDK whose libraries are copied (`kernel/7.3/work/axera-sdk`). `rootfs/build.sh` passes the path of this SDK to CMake on every run.
- `rootfs.tar` contains Axera's files, so it may not be redistributed.

### Installed packages

| Category | Packages |
|---|---|
| System | systemd, udev, dbus, kmod, e2fsprogs, sudo, login, Python 3 and so on |
| Network and connections | NetworkManager, wpa_supplicant, the OpenSSH server, adbd, `avahi-daemon` and `libnss-mdns` (for mDNS) |
| Video | GStreamer (tools, base, good, bad), `gstreamer1.0-nice` and libsoup (for WebRTC) |
| Drawing | Only `core` and `imgproc` of OpenCV |

In the build of 2026-12-20, there were 457 packages, and `rootfs.tar` was about 1.0 GB. This size includes Axera's modules and libraries. `gstreamer1.0-nice`, `avahi-daemon` and `libnss-mdns` were added later. In the build of 2026-12-24, the addition of `avahi-daemon` and `libnss-mdns` increased the number of packages by 4, including their dependencies.

### ONNX Runtime

In addition to the Debian packages, ONNX Runtime 1.32.0 and its benchmark tool `onnxruntime_perf_test` are installed. [rootfs/onnxruntime/CMakeLists.txt](https://github.com/owhinata/llm630/blob/a9c772659e4c113df61bfbc39e25de62a28db2bf/rootfs/onnxruntime/CMakeLists.txt) downloads the source of ONNX Runtime (with a fixed SHA-256) and cross-builds only the library and `onnxruntime_perf_test`.

| Item | Description |
|---|---|
| Library | `/usr/local/lib/libonnxruntime.so.1.32.0`, with the symbolic link `libonnxruntime.so.1` |
| Benchmark tool | `/usr/local/bin/onnxruntime_perf_test` |
| Public headers | `build/onnxruntime/include` (on the computer). Not installed in the root file system |

- ONNX Runtime is built from the source because no distribution contains `onnxruntime_perf_test`. Neither the Debian 13 packages (1.21) nor the official archive for aarch64 (1.32.0) contains it (verified on 2026-12-23).
- `rootfs/build.sh` builds ONNX Runtime after the GStreamer elements. It is built only in the first run.
- The public headers are used to build the execution provider of [onnxruntime_benchmark](../development/onnxruntime_benchmark.md).
- `patch` and `python3` were added to the build container ([rootfs/Dockerfile](https://github.com/owhinata/llm630/blob/e7b5bf4bd9951ac234f36db07919c06c3cdba448/rootfs/Dockerfile)) for this build.
- In the build of 2026-12-23, `rootfs.tar` with ONNX Runtime was 995 MB (970 MB on 2026-12-20).

## Users and permissions

| Item | Setting |
|---|---|
| User | Only `debian`. It has no password |
| root | Locked. Login is not possible |
| `sudo` | Does not ask for a password |
| Groups of `debian` | `sudo`, `axera`, `adm`, `video`, `audio` |
| SSH | Public key authentication only. The public key is in `/etc/ssh/authorized_keys.d/debian` |
| Host name | `llm630`. `adb devices` also shows this name. On the network, the board can be reached as `llm630.local` (mDNS) |
| Locale | Only `C.UTF-8`. An SSH session also gets `C.UTF-8`, regardless of the `LANG` and `LC_*` of the computer |

- Users in the group `axera` can use the camera, the NPU and the encoders without root privileges. [Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md) explains how this works. Axera's libraries set a real-time priority for some threads, so this group is also allowed to do that.
- The public key is outside `/home` because `/home` is on the microSD card, and the card can be replaced.
- There is no password, so anyone who can connect over USB or serial can obtain root privileges ([Connecting to the board](../setup/connections.md)).
- The locale setting is in `/etc/locale.conf` (`LANG=C.UTF-8`). In an SSH session, sshd sets `LANG` and `LC_ALL` to `C.UTF-8` (`SetEnv LANG=C.UTF-8 LC_ALL=C.UTF-8` in [llm630.conf](https://github.com/owhinata/llm630/blob/d06613543c75baf37a771219c05afde6fceab72b/rootfs/files/etc/ssh/sshd_config.d/llm630.conf#L6-L10)), because the `LANG` and `LC_*` that the computer sends can name locales that the board does not have. An `LC_TIME` or the like received from the computer stays in the environment, but `LC_ALL` takes precedence over it. To use an added locale over SSH too, delete this line.
- On 2026-12-24, with Linux 7.3.10, we verified an SSH session from a computer whose `LANG` was `ja_JP.UTF-8`. There were 0 lines of warnings from `locale` and `perl`, and 0 lines of `pam_env` errors at login.

## Services that run at boot

| Item | Description |
|---|---|
| Loading the modules | Loads the 14 driver modules (`ax_osal` and Axera's 13) in a fixed order |
| `adbd` | Listens on USB only and runs as the user `debian`. Starts without waiting for the network |
| Serial console login | `ttyS0`, 115200 bps. Logs in automatically as `debian` |
| SSH | Generates the host keys at the first boot. Does not accept password authentication or logins as root |
| NetworkManager | Manages the network connections. Wi-Fi is not configured initially |
| `avahi-daemon` | Answers to `llm630.local` over mDNS. Does not publish services |
| `boot-good.service` | Sets the boot-success flag at the end of the boot process |
| Watchdog | systemd uses it with a timeout of 30 seconds. If systemd hangs, the board is reset |
| Time synchronization | `systemd-timesyncd`. The time is not correct until the board is connected to a network |

- `boot-good.service` runs after the loading of the modules, SSH, adbd and NetworkManager. If the board is reset before the boot-success flag is set, the stock system boots next ([Boot slots and recovery](../setup/boot_slots.md)).
- The kernel in slot A resets the board if no process has opened the watchdog about 5 minutes after boot. On Debian, systemd opens the watchdog, so this reset does not occur.
- The messages of Axera's libraries are recorded in the journal (`journalctl _COMM=PROGRAM`).
- `llm630.local` is the host name with `.local` appended. No configuration file was added for `avahi-daemon`. To connect from a computer with this name, the computer must also be able to resolve mDNS names (on Linux, Avahi and `libnss-mdns`). The connection steps are in [Connecting to the board](../setup/connections.md#ssh).
- With `libnss-mdns`, the board can also resolve other `.local` names. In the measurement of 2026-12-24, the resolution of a `.local` name that does not exist failed after 5.0 seconds.
- On 2026-12-24, we verified this with Linux 7.3.10, over Wi-Fi, with a Linux computer (Avahi and `libnss-mdns`). The computer resolved `llm630.local` (IPv4 and IPv6), and `ping` and SSH with this name succeeded. The board resolved the `.local` name of the computer.

## /home and microSD

An ext4 file system with the label `home` is mounted on `/home` ([fstab](https://github.com/owhinata/llm630/blob/6ddaaaf91fe8084f0524c80a062f23f69ec20342/rootfs/files/etc/fstab)).

- The mount sets `nofail` and a timeout of 10 seconds, so the board is designed to boot even when no file system with the label `home` is found. `/home` is then a directory on the eMMC. This was verified only with a card whose label was changed. Booting with the card removed has not been verified.
- A new card has no `/home/debian`. Debian creates it automatically at boot.
- In the test of 2026-12-20, the card was mounted in all 4 boots.

[Wi-Fi and microSD](../setup/wifi_sd.md) explains how to prepare a card.

## Data preserved across updates

`install.sh install` unpacks the new `rootfs.tar` and replaces the existing Debian with it.

| Target | State after an update |
|---|---|
| SSH host keys | Preserved |
| Wi-Fi settings (NetworkManager's connection profiles) | Preserved |
| `/home` on the eMMC | Preserved |
| `/home` on the microSD card | Not changed |
| The previous Debian installation | Kept in `/debian13.old`. Any older one is deleted |
| Other changes (packages installed with `apt install`, changes in `/etc` and so on) | Not preserved |

To keep a package, add it to `rootfs/packages` and rebuild the root file system.

## Boot time

The date and the kernel version of each measurement are in the Conditions column.

| Measured interval | Time | Conditions |
|---|---|---|
| Until boot is complete | About 21 seconds. No failed services | 2026-12-20, Linux 6.18. With only the build output of `rootfs/build.sh` unpacked to `/debian13` |
| Until SSH can connect | About 25 seconds | 2026-12-20, Linux 6.18. The first test in which the kernel booted `/debian13` directly |
| Until boot is complete (`systemd-analyze`) | 18.3 seconds (kernel 2.5 seconds + user space 15.9 seconds). No failed units. The 14 modules were loaded, and `/home` was on the microSD card | 2026-12-24, Linux 7.3.10. After `./install.sh install` of a `rootfs.tar` that contains only the 7.3.10 modules. An update of a board that already had this system |

## Implementation findings

- In Debian 13, `login` is not an essential package. Without it, login on the serial console is not possible.
- By default, `adbd` also listens on TCP port 5555. Listening on this port is disabled so that `adbd` does not accept connections from the network.
- `ping` by a non-root user fails without the recommended package `linux-sysctl-defaults`. This package is therefore in the list of packages.
- With the new C library (glibc 2.41), `memcpy` caused a SIGBUS when it accessed the memory of Axera's drivers. This was fixed on the kernel side ([OSAL](axera_osal.md)).
- At every boot, Debian 13 replaces `/etc/default/locale` with a symbolic link to `/etc/locale.conf` (`debian.conf` of `tmpfiles.d`). A configuration file placed at `/etc/default/locale` became a broken link, and a `pam_env` error was recorded in the journal at every login. The setting is therefore in `/etc/locale.conf`.

## Unverified items

- Ethernet has not been tested with a cable connected.
- mDNS has not been verified over Ethernet, with 2 boards that have the same host name, or with a Windows or macOS computer.
- Login on the serial console has not been verified since the locale setting was moved to `/etc/locale.conf`.
- Booting was verified with the label of the microSD card changed. Booting with the card removed has not been verified.
- The versions of GStreamer and Python in Buildroot were not investigated.
