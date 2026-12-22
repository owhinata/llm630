# Connecting to the board

There are three ways to get into Debian: adb, serial and SSH. The user is `debian`.

| Way | How to use it | Good for |
|---|---|---|
| adb (USB) | `adb shell` | Everyday work. Deploying and running apps use it too |
| Serial | 115200 bps | Reading the boot log. Trying a kernel |
| SSH (network) | `ssh -i ~/.ssh/llm630 debian@ADDRESS` | Using the board without a USB connection |

## Login rules

- The only user is `debian`. Root cannot log in.
- **There is no password.** adb and serial give a shell without asking, and `sudo` does not ask for a password either.
- SSH takes only the key that was put in at build time. You cannot log in with a password.

!!! warning "Whoever has the board in hand can become root"
    Anyone who connects USB or serial gets a shell without a password and can use `sudo`. Take care when you put the board where people can reach it.

## adb (USB)

Connect the board's USB-C port for data (OTG) to the computer. If you do not know which port it is: it is the one that makes a device appear in `adb devices` when you connect it.

```bash
adb devices                 # llm630  device
adb shell                   # shell of the user debian
adb push FILE /home/debian/work/
adb pull /home/debian/work/FILE .
```

The name `llm630` that `adb devices` shows is the board's host name.

To open the port of a server that runs on the board from the computer, use `adb forward`. The `run` target of the apps does this automatically ([Build and run an app](../development/app_basics.md)).

```bash
adb forward tcp:8080 tcp:8080   # 127.0.0.1:8080 of the computer -> 8080 of the board
```

## Serial

The board has two USB-C ports. The one that is not the port for data (OTG), which adb uses, is connected to a USB-to-serial converter chip. Connect this one to the computer, and a serial device (such as `/dev/ttyACM0`) appears on the computer. The speed is 115200 bps.

```bash
picocom -b 115200 /dev/ttyACM0
```

You see the log from right after power on. When Debian has started, it logs in automatically as the user `debian`.

When neither the network nor adb works any more, serial is what you can rely on. Always keep it connected when you change a kernel or a device tree and try it.

## SSH

Use it after you connect the board to a network ([Wi-Fi setup](wifi_sd.md)).

```bash
ssh -i ~/.ssh/llm630 debian@ADDRESS
```

- `rootfs/build.sh` makes the key `~/.ssh/llm630`. To use another key, build with `SSH_KEY=FILE.pub rootfs/build.sh`.
- The public key goes to `/etc/ssh/authorized_keys.d/debian`, not to `/home`. SSH still works after you swap the microSD card.
- The board makes the host keys at its first start, and an [update](getting_started.md#update) keeps them too.

To find the board's address, run `hostname -I` on the board.

## Power off

Stop the board before you unplug the cable.

```bash
sudo poweroff
```

## When you start the stock system

The stock system in [slot B](boot_slots.md) has a different way to log in. `adb shell` gives a root shell, and SSH uses root too. The user `debian` and the key `~/.ssh/llm630` belong to Debian only.
