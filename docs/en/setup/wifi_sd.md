# Wi-Fi and microSD

Right after installation, Debian is not connected to Wi-Fi, and `/home` is on the eMMC. This page explains how to set up Wi-Fi and how to mount a microSD card on `/home`.

## Wi-Fi

The board uses an ESP32-C6 for Wi-Fi. It supports **2.4 GHz only**. **Attach the supplied external antenna.** In a measurement, the received signal strength dropped by about 20 dB without the antenna.

Log in to the board with adb or serial, and configure Wi-Fi with NetworkManager's `nmcli`.

```bash
nmcli device wifi list                      # list of the detected access points
nmcli device wifi connect SSID --ask        # prompts for the password
hostname -I                                 # the board's address
```

Replace `SSID` with the SSID of the access point to connect to. The board saves the settings and connects automatically from the next boot on. An [update](getting_started.md#update-the-kernel-and-debian) keeps them too.

Once connected, a computer on the same network can reach the board by the name `llm630.local` (multicast DNS). For the SSH procedure, see [Connecting to the board](connections.md#ssh).

### Check the signal strength

`SIGNAL` in `nmcli device wifi list` is not in dBm; it is a value from 0 to 100. NetworkManager converts -40 dBm or more to 100 and -100 dBm to 0 (75 is -55 dBm). The following command shows the received signal strength in dBm.

```bash
cat /proc/net/wireless
```

In measurements on this board, it was around -55 dBm even with an access point placed nearby.

### When a weak signal interrupts the video

NetworkManager passes the background scan setting `bgscan` (with the value `simple:30:-70:86400`) to wpa_supplicant. A background scan looks for other access points while the connection stays up. With this setting, the board runs a background scan every 30 seconds while the received signal strength is below -70 dBm. In a measurement, communication stopped for about 1.7 seconds at every scan (observed 8 times during a UDP transmission).

To prevent these interruptions, lock the connection to one access point. `nmcli device wifi list` shows the BSSID.

```bash
sudo nmcli connection modify PROFILE wifi.bssid BSSID
sudo nmcli connection up PROFILE
```

`PROFILE` is the name of the connection profile, which `nmcli connection show` lists. For a connection made with `nmcli device wifi connect`, it is the same as the SSID.

## Mount the microSD card on /home

Debian mounts an ext4 file system with the label `home` on `/home`. Apps are deployed to `/home/debian/work/`, so with a microSD card they do not use up space on the eMMC.

### Prepare a card

On a computer, format the partition of the microSD card as ext4 and set the label to `home`.

!!! danger "The data on the specified partition is deleted"
    Replace `/dev/sdX1` with the device name of the microSD card's partition. You can check the device name with `lsblk`. If the partition is mounted, unmount it first. If you specify the wrong device name, you lose the data on another disk of the computer.

```bash
sudo mkfs.ext4 -L home /dev/sdX1
```

### Insert the card and verify the mount

Insert the card into the board, then switch the power on. On a new card, the home directory `/home/debian` is created automatically at boot.

```bash
findmnt /home      # one line of output: the card is mounted. No output: /home is a directory on the eMMC
```

- `/etc/fstab` sets `nofail` and `x-systemd.device-timeout=10s`, so the board is designed to boot even when no file system with the label `home` is found. `/home` is then a directory on the eMMC. This was verified only with a card whose label was changed. Booting with the card removed has not been verified.
- Files that were in the `/home` on the eMMC are not copied to the card. Copy the files that you need manually.
- The SSH public key is outside `/home`, so you can still log in with SSH after you change the card.
