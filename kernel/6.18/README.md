# Linux 6.18 for the LLM630 Compute Kit

```bash
kernel/build.sh        # once: compiler, build container and signing tools
kernel/6.18/build.sh   # results in kernel/out/6.18
```

**Boots from slot B (tested 2026-12-19).** eMMC, USB (adb), Wi-Fi, I2C, the temperature sensor and
both CPUs work, and the watchdog returns the board to slot A. Bluetooth is detected but was not
used. Ethernet was not tested with a cable. The NPU, camera, video codec and display drivers of the stock system are
built for 4.19 and do not load here.

| File | Contents |
|---|---|
| `versions.env` | Pinned sources: [onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e) (6.18.57 for the AX630C NanoKVM Pro) and ESP-Hosted-NG |
| `m5stack-llm630-compute-kit.dts` | This board: memory layout, eMMC and SDIO timing, Ethernet, I2C, LEDs |
| `llm630.config` | Options on top of `ax630c_nanokvm_pro_defconfig` |
| `esp_hosted_ng/`, `patches/` | The ESP32-C6 Wi-Fi/Bluetooth driver, built in |
| `onekvm_osdrv/` | Build files for the open NPU driver from [onekvm/osdrv-ax620e](https://github.com/onekvm/osdrv-ax620e), a module |

## Differences from the stock kernel that matter in tests

- The command line is built in, because U-Boot's stored one hides the console.
- The root file system is mounted read-only.
- The watchdog resets the board about 5 minutes after the start unless something opens
  `/dev/watchdog`. After a reset from slot B, the board starts slot A.
- There is no `/dev/mem`: the board's start scripts write to registers whose clocks may be off.
- The console log is kept in the same memory as the stock kernel's (`ramoops`), so it can be
  read in `/sys/fs/pstore` or `/var/lib/systemd/pstore` after returning to slot A.
- The Wi-Fi driver must have the version of the ESP32-C6's firmware (NG-1.0.3.0.2).

## NPU

**Works (tested 2026-12-19):** YOLO11n and MobileNetV2 give the same output, byte for byte, as the
stock kernel, at the same speed. Qwen2.5 0.5B runs with [npu_llm](../../apps/npu_llm/README.md).
The module `onekvm_ax630c_npu` is not loaded at boot. It creates `/dev/onekvm-ax-npu`, which is not
compatible with Axera's libraries; other models need the runtime of [onekvm/onekvm-npu](https://github.com/onekvm/onekvm-npu).

Linux now uses 3 GiB of memory, of which 1 GiB (0xc0000000) is the pool for NPU buffers.
