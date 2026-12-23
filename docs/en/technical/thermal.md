# Thermal throttling

This page explains the temperature of the SoC under a sustained heavy load, and the mechanism that lowers the CPU and NPU frequencies when the temperature rises (thermal throttling). In a measurement with Linux 6.18 and a heat sink attached, the temperature stabilized at around 98 °C when object detection and video streaming ran for about 15 minutes. The upper limit of the SoC is 125 °C. The kernel lowers the frequencies from 105 °C and shuts down the board at 120 °C.

In the measurements, lowering the frequencies hardly lowered the temperature. We assume that this is because the voltage is not changed (a guess). The settings therefore start throttling at a temperature (105 °C) at which the normal load is not throttled.

```mermaid
flowchart LR
  T["Temperature sensor of the SoC"] --> Z["thermal zone<br>soc-thermal"]
  Z -- "From 105 °C" --> W["Lowers the CPU and the NPU<br>one step at a time"]
  Z -- "From 112 °C" --> H["CPU to 208 MHz<br>NPU to 416 MHz"]
  Z -- "120 °C" --> C["Shuts down the board"]
  W --> CPU["cpufreq<br>CPU: 1200, 800, 500, 208 MHz"]
  W --> NPU["devfreq<br>NPU: 800, 594, 500, 416, 24 MHz"]
  H --> CPU
  H --> NPU
```

## Frequency limits

Normally, the CPU runs at 1200 MHz and the NPU at 800 MHz.

| Temperature | CPU | NPU |
|---|---|---|
| Below 105 °C | 1200 MHz | 800 MHz |
| From 105 °C | Lowered one step at a time, down to 500 MHz | Lowered one step at a time, down to 416 MHz |
| From 112 °C | 208 MHz | 416 MHz |
| 120 °C | The board shuts down | The board shuts down |

- The frequency goes down a step only while the temperature keeps rising. If the temperature does not change, the frequency stays at that step.
- When the temperature falls, the frequencies return to their original values. This happens at 2 °C below 105 °C and 2 °C below 112 °C respectively.
- While the frequencies are throttled, detection takes longer and the frame rate of the video drops (see "Measurements" below).

## How it works

The settings are in the [thermal zone](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts#L528-L576) of the device tree.

| Item | Description |
|---|---|
| Temperature sensor | The sensor built into the SoC. `thermal_zone0` (`soc-thermal`) |
| Control method | The kernel's `step_wise`. While throttling is active, it reads the temperature every 250 ms |
| CPU | `cpufreq-dt`. The 2 CPUs share one clock, so there is one cooling device |
| NPU | `devfreq`. Created by the OS abstraction layer (OSAL) between Axera's drivers and the kernel |

### CPU

The cpufreq governor is `performance`. Without throttling, the CPU always runs at the highest frequency. No voltages are specified.

### NPU

Axera's NPU driver registers a mechanism that changes the frequency (devfreq) by calling an OSAL function. On the kernels of this repository (7.3 and 6.18), [the OSAL handles this call](https://github.com/owhinata/llm630/blob/2764fd0edf1d8f54da2e61fc700caf4f9907b6d9/kernel/6.18/axera_osal/osal_dev.c#L617-L754) and creates a kernel devfreq device.

- This applies only to blocks whose device tree node has `#cooling-cells`. Currently, that is only the NPU.
- The governor is set to `performance`. The driver requests `userspace`. However, `userspace` keeps the last frequency that was set, so the frequency did not return when the temperature fell (verified on 2026-12-21).

### Other blocks

The ISP, the VPP, the GDC, the TDP and the encoders run at the frequency that the driver sets initially. This was verified on 2026-12-22 in the kernel log at boot.

| Block | Frequency |
|---|---|
| Main part of the ISP | 416 MHz |
| Infrared part of the ISP | 297 MHz |
| Bus of the ISP, VPP, GDC, TDP, H.264 and JPEG encoders | 533 MHz |

No devfreq is set up for these blocks. They process a fixed amount of frames from the camera, so we assumed that lowering the frequency would only increase the number of dropped frames and would not reduce the heat (a guess). To set one up, add `#cooling-cells` to the device tree node. The OSAL can handle up to 8 blocks.

### No voltage scaling

Lowering the voltage along with the frequency is not implemented. The stock device tree does not specify voltages per frequency either. Data on how far the voltage can be lowered at each frequency is not available either.

## Verification method

```bash
cat /sys/class/thermal/thermal_zone0/temp                    # temperature, in 1/1000 °C
cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq    # CPU frequency, in kHz
cat /sys/class/devfreq/*/cur_freq                            # NPU frequency, in Hz
```

The kernel has a test feature enabled that emulates a temperature (`CONFIG_THERMAL_EMULATION`).

```bash
echo 107000 | sudo tee /sys/class/thermal/thermal_zone0/emul_temp    # emulate 107 °C
echo 0 | sudo tee /sys/class/thermal/thermal_zone0/emul_temp         # stop the emulation
```

!!! warning "Do not write 120000 or more"
    The settings shut down the board when 120 °C or more is emulated.

The behavior was verified with this method on 2026-12-21. A check on 2026-12-22 with 6.18.70 gave the same result. A check on 2026-12-23 with 7.3.10 also gave the same result ([The Linux 7.3 kernel](kernel_7.3.md#test-results)).

| Emulated temperature | CPU | NPU |
|---|---|---|
| 107 °C | 800 MHz | 594 MHz |
| 114 °C | 208 MHz | 416 MHz |
| 102 °C | Returns to 1200 MHz | Returns to 800 MHz |

When 107 °C was kept, the CPU stayed at 800 MHz. This is because the frequency does not go down to the next step unless the temperature keeps rising.

## Measurements

All measurements were made on 2026-12-21 with Linux 6.18 and a heat sink attached. They were not repeated with Linux 7.3. The room temperature was not measured. The load was [webrtc_detect](../development/webrtc_detect.md): detection with YOLO26s (640 × 640), H.264 encoding at 1280 × 720 and sending over WebRTC. The receiver was a headless Chrome.

### Without throttling

| Elapsed time | Temperature |
|---|---|
| Start | 52 °C |
| 5 minutes | 88 °C |
| 10 minutes | 98 °C |
| 10 to 15 minutes | Almost constant at 97 to 98.6 °C |

The temperature was recorded every 30 seconds for 15 minutes from the start. By the count of the app, 28,003 frames were detected and 7 frames were dropped. The total of 28,010 frames corresponds to about 15.5 minutes at 30 fps. The frame rate in the browser (calculated from the frames decoded in about the last second, and recorded every 30 seconds) was also 30 fps.

With detection only (no browser) for 3 minutes, the temperature went from 47.6 °C to 66.5 °C in 1 minute and to 74.5 °C in 3 minutes, and was still rising.

### Throttling from 95 °C

At first, we tried settings that throttle from 95 °C (at 95 °C, the CPU down to 800 MHz and the NPU down to 500 MHz; at 105 °C, the CPU down to 208 MHz and the NPU down to 416 MHz). The results of the same load for the same time (about 15.5 minutes) are as follows (the temperature at the start was 63.7 °C). The detection time, the detected frames and the dropped frames are counted by the app over the whole run. The frame rate in the browser is calculated from the frames decoded in about the last second, and was recorded every 60 seconds in this test.

| Item | No throttling | Throttling from 95 °C |
|---|---|---|
| Stable temperature | 97 to 98.6 °C | 97 to 98.6 °C |
| Detection time including preprocessing (mean) | About 28 ms | 33.9 ms |
| Detected frames | 28,003 frames | 25,142 frames |
| Dropped frames | 7 frames | 2,873 frames |
| Frame rate in the browser | 30 fps | 24 to 26 fps |

The temperature exceeded 95 °C after 5.5 minutes. The CPU went down to 800 MHz, and the NPU switched between 500 MHz and 594 MHz. The temperature did not fall, and only the frame rate of the video dropped. For about 50 seconds right after the frequencies began to fall, the video stalled several times.

### Lowering the maximum frequency manually

Next, we lowered the maximum frequencies manually, for 3 minutes each. The temperature at the start was 97 to 98 °C.

| Maximum (CPU / NPU) | Temperature | Frame rate in the browser |
|---|---|---|
| 800 MHz / 500 MHz | 97.2 to 97.9 °C (no change) | 25 fps |
| 500 MHz / 416 MHz | 96.4 → 95.0 °C (fell by about 2 °C) | 20 fps |
| 208 MHz / 416 MHz | 94.3 → 88.4 °C (fell by about 9 °C, and was still falling) | 10 to 14 fps |

### Findings

- The voltage does not change, so as long as the processing keeps up, lowering the frequency does not reduce the heat much. The temperature falls only when the amount of processing drops considerably (a guess from the measurements).
- With the settings that throttle from 95 °C, the temperature did not change and only the frame rate of the video dropped. We therefore changed the temperature at which throttling starts to 105 °C. The normal load (around 98 °C) is not throttled. Throttling occurs only when the temperature reaches 105 °C.
- 105 °C is the same temperature at which the example settings of Axera's library lower the frequency.

## Differences from the stock kernel

The stock 4.19 device tree has temperature thresholds, but does not specify what to throttle (cooling-maps). The stock kernel itself does not lower the frequencies. On the stock system, we assume that the apps that use Axera's library lower the frequencies (this comes from examining the library; the behavior is unverified).

On the kernels of this repository (7.3 and 6.18), the kernel throttles the frequencies and does not depend on the apps.

## Unverified items

- The room temperature was not measured. In a hot room, the temperature will probably rise further (a guess).
- No measurements were made without a heat sink.
- The temperature when the large language model (LLM) app [npu_llm](../development/npu_llm.md) runs for a long time was not measured.
- The behavior when the actual temperature exceeds 105 °C was verified only with an emulated temperature. The shutdown at 120 °C was not verified with an actual temperature either.
- Whether the heat decreases when the frequencies of the ISP and the encoders are lowered is unverified.
