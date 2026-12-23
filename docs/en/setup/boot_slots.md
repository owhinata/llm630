# Boot slots and recovery

The board has two boot slots, A and B, each with a kernel and a device tree. After the [installation](getting_started.md), slot A holds Linux 7.3 and slot B holds the stock kernel. If the board is reset before the kernel of slot A finishes booting, the stock system boots automatically at the next boot.

## Boot slot selection

| Operation or state | Slot that boots next |
|---|---|
| Power on | A |
| Reboot after Debian (A) has set the boot-success flag | A |
| Reset before the boot-success flag of A is set (kernel panic, watchdog) | B |
| Reboot after `sudo boot-slot B` | B |
| Reboot from the stock system (B) | A |

Two kinds of information in a register of the SoC determine the slot that boots next. The first boot loader (SPL) reads this register at every boot.

- **Slot selection bits**: specify the slot to boot next. `boot-slot A` and `boot-slot B` change these bits.
- **Boot-success flag**: indicates that the system of the slot has finished booting. Debian sets this flag at the end of its boot process (`boot-good.service`).

If the board is reset before the boot-success flag is set, the SPL switches to the other slot at the next boot. After Debian has set the boot-success flag, a reboot without changing the boot slot boots from A again.

```mermaid
flowchart TB
  P(["Power on"]) --> A
  A["Slot A<br>Linux 7.3 + Debian 13"]
  B["Slot B<br>Stock Linux 4.19 + Ubuntu 22.04"]
  A -- "Reset before the boot-success flag is set (kernel panic, hang)<br>or a reboot after sudo boot-slot B" --> B
  B -- "Reboot" --> A
```

- With the kernel of slot A (7.3 and 6.18), a kernel panic resets the board after 10 seconds (`panic=10` on the kernel command line). If the kernel hangs, the watchdog resets the board.
- If one of these resets happens before the boot-success flag of slot A is set, the stock system (B) boots next. If it happens after the flag is set, the selection logic of the SPL boots from A again (not measured).
- We measured a kernel panic and a hang with the boot-success flag left unset. The stock system became reachable 26 seconds after the kernel panic and 44 seconds after the hang (2026-12-20, 6.18.57).
- The stock system sets the slot selection bits to A at every boot. A reboot from the stock system therefore makes the board retry booting Debian (A).
- When you switch the power off and on again, the board always boots from A.

## Check and switch the boot slot

Run `boot-slot` on Debian.

```bash
sudo boot-slot        # shows the current slot: running from A, register 0x...
sudo boot-slot B      # boot the stock system at the next reboot
sudo reboot
```

To go back from the stock system to Debian, just reboot.

## Log of a failed boot

The kernel of slot A saves its console log in the same memory area as the stock kernel (`ramoops`). When the stock system has booted instead, you can read the log of the failed boot from there.

```bash
ls /sys/fs/pstore /var/lib/systemd/pstore   # run on the stock system; check both
ls /var/lib/systemd/pstore                  # run on Debian; the log of the previous boot
```

On the stock system, `systemd-pstore` moves the log from `/sys/fs/pstore` to `/var/lib/systemd/pstore` at boot. When 7.3.10 in slot A failed to boot and the stock system booted, `/sys/fs/pstore` was empty, and the console log of the failed boot was in `/var/lib/systemd/pstore/console-ramoops-0` (2026-12-23).

With the [serial console](connections.md#serial) connected, you can watch the boot log in real time.

## Restore the stock kernel

To restore the stock kernel in slot A, run `restore` with a backup on the computer.

```bash
./install.sh restore backups/DATE
```

`restore` writes `12-dtb.img` and `14-kernel.img` (the device tree and the kernel of slot A) from the specified backup to slot A. If the backup has `modules-RELEASE.tar` (the modules of that kernel), it also writes `/lib/modules/RELEASE` of Debian back. If a file recorded in `SHA256SUMS` is missing or its hash does not match, `restore` exits without writing anything. The backup that contains the stock kernel is the first one. Run `restore` with the first backup and reboot the board, and the stock system boots.

`restore` does not restore slot B. It does not restore the root file system either, except for the modules above. `/debian13` and `/debian13.old` stay.

## Notes and limitations

!!! warning "The two systems are in the same partition"
    The stock system and Debian are in the same root file system partition. If that partition is damaged, neither boots. The boot slots can recover only from problems with the kernel and the device tree.

- The kernel of slot A (7.3 and 6.18) resets the board if no process has opened `/dev/watchdog` about 5 minutes after boot. On Debian, systemd opens `/dev/watchdog`, so this reset does not occur.
- When `install.sh` does not copy the stock kernel to slot B (for example, when it updates Debian), it checks the kernel partition of slot B before it writes to slot A. It checks two things: that the partition has an image header (magic number), and that its contents are not the same as the kernel image that it is about to write. If either check fails, it does not write. It does not check that the kernel is the stock one (a kernel from another build also passes). `install.sh kernel` performs the same check.
- The slot selection bits and the boot-success flag are in a register of the SoC and are lost when the power is switched off. That is why the board always boots from A right after power on.
