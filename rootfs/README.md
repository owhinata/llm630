# Root file system: Debian 13

Makes a small Debian 13 (trixie) for the [6.18 kernel](../kernel/6.18/README.md): network, SSH, adb,
GStreamer, OpenCV's `core` and `imgproc`, Axera's drivers and the libraries of their SDK.

```bash
kernel/6.18/build.sh   # once: the drivers and the SDK's libraries
rootfs/build.sh        # about 5 minutes; result: build/rootfs/rootfs.tar
```

It runs in Docker and needs Linux 6.7 or later on the computer. `rootfs.tar` contains Axera's files,
which may not be redistributed.

| File | |
|---|---|
| `packages` | Debian packages; recommended packages are not added |
| `files/` | Files copied into the root file system |

- **Login:** root, only with the SSH key `~/.ssh/id_ed25519.pub` (`SSH_KEY=FILE` for another). There is no
  password. adb over USB and the serial console give a root shell without asking.
- **Wi-Fi:** not set up; use `nmcli device wifi connect NAME --ask`.
- **Axera's drivers** are loaded at boot (`files/etc/modules-load.d/axera.conf`). The libraries are in
  `/opt/axera/lib`.
- **Watchdog:** systemd uses it, so the kernel's reset after five minutes does not happen.

**Tested 2026-12-20:** unpacked to a directory beside the stock root file system, and started from the stock
system under 6.18 with `systemctl switch-root`. Wi-Fi, SSH, adb, the serial console, GStreamer 1.26.2 with a
test picture, [camera_detect](../apps/camera_detect/README.md) and [npu_llm](../apps/npu_llm/README.md)
worked. The kernel cannot start it directly yet. Ethernet was not tested.
