# Wi-Fi and microSD

Right after the installation, Debian is not connected to Wi-Fi. `/home` is on the eMMC. This page explains how to set up Wi-Fi and how to make the microSD card `/home`.

## Wi-Fi

The board's Wi-Fi is an ESP32-C6 and can use **2.4 GHz only**. **Attach the supplied external antenna.** Without it, the signal was about 20 dB weaker.

Get into the board with adb or serial, and set Wi-Fi up with NetworkManager's `nmcli`.

```bash
nmcli device wifi list                      # the access points in sight
nmcli device wifi connect NAME --ask        # asks for the password
hostname -I                                 # the board's address
```

The board saves the settings and connects automatically from the next start on. An [update](getting_started.md#update) keeps them too.

### Check the signal strength

`SIGNAL` in `nmcli device wifi list` is not in dBm; it is a value from 0 to 100. NetworkManager converts -40 dBm or more to 100 and -100 dBm to 0 (75 is -55 dBm). The following shows the real dBm.

```bash
cat /proc/net/wireless
```

On this board, it was around -55 dBm even with an access point right next to it.

### When the video stops with a weak signal

With a weak signal (below -70 dBm), the board looks for a better access point every 30 seconds. During that, nothing gets through for about 1.7 seconds. To prevent that, tie the connection to one access point. `nmcli device wifi list` shows the BSSID.

```bash
sudo nmcli connection modify NAME wifi.bssid BSSID
sudo nmcli connection up NAME
```

## Use the microSD card as /home

Debian uses an ext4 file system with the label `home` as `/home`. Apps go to `/home/debian/work/`, so with a microSD card they do not use up the eMMC.

### Prepare a card

On a computer, format the card's partition as ext4 and set the label to `home`.

!!! danger "Everything on the card is deleted"
    Replace `/dev/sdX1` with the name of the card's partition. You can check it with `lsblk`. If you get it wrong, you delete another disk of the computer.

```bash
sudo mkfs.ext4 -L home /dev/sdX1
```

### Use it

Insert the card into the board, then switch the power on. On a new card, the home directory `/home/debian` is made automatically at the start.

```bash
findmnt /home      # one line of output: the card is in use. No output: a directory on the eMMC
```

- The board starts without a card too. Then `/home` is a directory on the eMMC.
- Files that were in the `/home` on the eMMC do not move to the card. Copy what you need yourself.
- The SSH key is outside `/home`, so SSH still works after you change the card.
