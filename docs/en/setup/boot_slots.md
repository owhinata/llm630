# Boot slots and recovery

The board has two boot slots, each with a kernel and a device tree. After the [installation](getting_started.md), A has Linux 6.18 and B the stock kernel. When 6.18 cannot start, the stock system starts by itself.

## Which slot starts

| | Slot that starts |
|---|---|
| Power on | A |
| Reset after a good start | The same slot |
| Reset before a good start | The other slot |

At the end of its start, Debian sets a mark that says "good start" (`boot-good.service`). When a reset comes before the mark is set, the board uses the other slot next. On a reboot after the mark is set, the same slot starts again.

```mermaid
flowchart TB
  P(["Power on"]) --> A
  A["Slot A<br>Linux 6.18 + Debian 13"]
  B["Slot B<br>Stock Linux 4.19 + Ubuntu 22.04"]
  A -- "Reset before the start is complete (panic, freeze)<br>or a reboot after sudo boot-slot B" --> B
  B -- "Reboot" --> A
```

- When 6.18 stops in the middle of its start, the stock system starts. In tests, the board switched to the stock system 26 seconds after a kernel panic, and 44 seconds after the kernel froze (measured on 2026-12-20 with 6.18.57).
- The stock system sets the next start back to A. Another reboot tries Debian again.
- When you switch the power off and on again, the board always starts from A.

## Show and switch the slot

Use `boot-slot` on Debian.

```bash
sudo boot-slot        # shows the current slot: running from A, register 0x...
sudo boot-slot B      # start the stock system at the next reboot
sudo reboot
```

To go back from the stock system to Debian, just reboot.

## The log of a failed start

The 6.18 kernel leaves its console log in the same place as the stock kernel (`ramoops` in memory). When the stock system started instead, you can read the log of the failed start from there.

```bash
ls /sys/fs/pstore                 # on the stock system
ls /var/lib/systemd/pstore        # on Debian: the log of the previous start
```

With [serial](connections.md#serial) connected, you can watch the boot log as it comes.

## Go back to the original kernel

To put the stock kernel back into slot A, run `restore` with a backup on the computer.

```bash
./install.sh restore backups/DATE
```

The backup that has the stock kernel is the first one. After a reboot, the board is as before the installation, except that `/debian13` stays in the root file system.

## Things to know

!!! warning "The two systems are in the same partition"
    The stock system and Debian are in the same root file system partition. If that partition is damaged, neither starts. The slots protect only against failures of the kernel and the device tree.

- The 6.18 kernel resets the board if nothing has opened `/dev/watchdog` about 5 minutes after the start. On Debian, systemd opens it, so the reset does not happen.
- `install.sh` checks that slot B has the stock kernel before it writes to A. When B has 6.18, it does not write.
- The mark that selects the slot is lost when the power is switched off. That is why the board always uses A right after power on.
