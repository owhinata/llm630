# LLM630 Compute Kit kernel

Rebuilds the stock Linux 4.19.125 of the LLM630 Compute Kit from source, in Docker.

```bash
kernel/4.19/build.sh   # fetch, patch, configure, build; results in build/kernel-4.19
```

The inputs are pinned in `versions.env`: kernel.org's 4.19.125, M5Stack's patches
([dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux) at `071d313`) and
Arm's GCC 10.3-2021.07, the compiler named in the board's `/proc/version`.

Compared with the board on 2026-12-19 (image built 2025-03-26):

| | Result |
|---|---|
| `.config` | Identical to `/proc/config.gz` |
| `Image` | Identical except the build ID, when built with the board's build user, host and date |
| Device tree | Identical to the board's `dtb` partition |
| Compressed and signed images | Byte-identical when made from the board's own `Image` and DTB |
| Modules | Same 35; `esp32_sdio.ko` and `dtbocfg.ko` are built out of tree and not covered here |
| Symbols needed by the vendor's `/soc/ko/*.ko` | All 420 available |

`-mcpu=cortex-a53` is needed for this: Buildroot's compiler wrapper adds it, and without it
the kernel is 128 KB smaller.

`build.sh sign` makes `kernel_signed.img` and `dtb_signed.img` for the board's `kernel` and
`dtb` partitions, with M5Stack's published test key.

The rebuilt kernel was booted from `kernel_b` on 2026-12-19: Wi-Fi, all 29 loaded modules and an
NPU model worked as with the stock kernel. The `ax_*.ko` drivers have no public source.

Axera's files say that they may not be copied or distributed without its consent, so this
repository only downloads them. Do not commit the contents of `dl/`, `work/` or `build/`.
