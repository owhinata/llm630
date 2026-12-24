# Connecting to the board

You can log in to Debian in three ways: adb, serial and SSH. The login user is `debian`.

| Method | Usage | Main use |
|---|---|---|
| adb (USB) | `adb shell` | Everyday development work. Transferring and running apps also use it |
| Serial | 115200 bps | Reading the boot log. Testing a modified kernel |
| SSH (network) | `ssh -i ~/.ssh/llm630 debian@llm630.local` | Using the board without a USB connection |

## Login and authentication

- `debian` is the only user that can log in. You cannot log in as root.
- **No password is set.** adb and serial open a shell without authentication, and `sudo` does not ask for a password either.
- SSH allows public key authentication only. You log in with the public key that was registered at build time. You cannot log in with a password.

!!! warning "Anyone with physical access to the board can get root privileges"
    Anyone who connects USB or serial can log in to a shell without a password and use `sudo`. Take care when you put the board where other people can reach it.

## adb (USB)

Connect the board's data (OTG) USB-C port to the computer. If you do not know which port it is, connect one and run `adb devices`. The port that makes a device appear is the OTG port.

Run the following commands on the computer.

```bash
adb devices                 # llm630  device
adb push FILE /home/debian/work/
adb pull /home/debian/work/FILE .
```

The name `llm630` that `adb devices` shows is the board's host name.

To log in to a shell on the board, run `adb shell` on the computer. The commands that you enter after that run on the board.

```bash
adb shell                   # shell of the user debian
```

To access a server that runs on the board from the computer, forward the board's port to the computer with `adb forward` (port forwarding). Run this command on the computer, too. The `run` target of an app automatically forwards the port that the app's `CMakeLists.txt` specifies ([Build and run an app](../development/app_basics.md)).

```bash
adb forward tcp:8080 tcp:8080   # 127.0.0.1:8080 on the computer -> 8080 on the board
```

## Serial

The board has two USB-C ports. The one that is not the data (OTG) port, which adb uses, is connected to a USB-to-serial converter IC. Connect this port to the computer, and a serial device (such as `/dev/ttyACM0`) appears on the computer. The baud rate is 115200 bps.

```bash
picocom -b 115200 /dev/ttyACM0
```

You can read the log from right after power-on. When Debian has booted, it logs in automatically as the user `debian`.

Even when neither the network nor adb works, you can still check the state of the board over serial. Always keep serial connected when you test a modified kernel or device tree.

## SSH

Use it after you connect the board to a network ([Wi-Fi setup](wifi_sd.md)).

```bash
ssh -i ~/.ssh/llm630 debian@llm630.local
```

`llm630.local` is an mDNS (multicast DNS) name: the board's host name with `.local` appended. Avahi on the board answers to this name on the local network. You do not need to find the board's address. The computer also needs a function that resolves `.local` names. A computer with Linux uses Avahi and `libnss-mdns`.

- If the key pair `~/.ssh/llm630` does not exist, `rootfs/build.sh` generates it. To register another public key, build with `SSH_KEY=FILE.pub rootfs/build.sh`.
- The public key is placed in `/etc/ssh/authorized_keys.d/debian`, not in `/home`. You can still log in with SSH after you swap the microSD card.
- The board generates its host keys at the first boot. An [update](getting_started.md#update-the-kernel-and-debian) keeps them too.
- The locale of an SSH session is `C.UTF-8`. `C.UTF-8` is the only locale on the board, so sshd sets `LANG` and `LC_ALL` to `C.UTF-8` (`SetEnv LANG=C.UTF-8 LC_ALL=C.UTF-8` in `/etc/ssh/sshd_config.d/llm630.conf`). An `LC_TIME` or the like received from the computer stays in the environment, but `LC_ALL` takes precedence over it. To use a locale that you add over SSH too, remove this line.

If the computer cannot resolve `.local` names, specify the board's address instead of `llm630.local`. To find the board's address, run `hostname -I` on the board.

The following was confirmed on 2026-12-24 with Linux 7.3.10, over Wi-Fi, from a computer with Linux (Avahi and `libnss-mdns`).

- The computer resolved `llm630.local` to IPv4 and IPv6 addresses, and `ping` and SSH with this name succeeded. The host key was the same as with a connection by address.
- In an SSH session from a computer with `LANG=ja_JP.UTF-8`, the locale was `C.UTF-8`, and `locale` and `perl` printed 0 lines of warnings.

Ethernet, two boards with the same host name on one network, and name resolution from a computer with Windows or macOS are unverified.

## Power off

Shut the board down before you unplug the cable.

```bash
sudo poweroff
```

## When you boot the stock system

The stock system in [slot B](boot_slots.md) has a different way to log in. `adb shell` gives a root shell, and SSH uses root too. The user `debian` and the key `~/.ssh/llm630` work on Debian only.
