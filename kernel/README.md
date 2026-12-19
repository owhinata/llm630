# LLM630 Compute Kit kernel

Rebuilds the stock Linux 4.19.125 of the LLM630 Compute Kit from source, in Docker.

```bash
kernel/build.sh        # fetch, patch, configure, build; results in kernel/out
```

The inputs are pinned in `versions.env`: kernel.org's 4.19.125, M5Stack's patches
([dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux) at `071d313`) and
Arm's GCC 10.3-2021.07, the compiler named in the board's `/proc/version`.

Compared with the board on 2026-12-19 (image built 2025-03-26):

| | Result |
|---|---|
| `.config` | Identical to `/proc/config.gz` |
| Device tree | Identical except `bootargs`, which U-Boot replaces |
| Modules | Same 35; `esp32_sdio.ko` and `dtbocfg.ko` are built out of tree and not covered here |
| Symbols needed by the vendor's `/soc/ko/*.ko` | All 420 available |

The rebuilt kernel has not been booted yet. The `ax_*.ko` drivers have no public source.

Axera's files say that they may not be copied or distributed without its consent, so this
repository only downloads them. Do not commit the contents of `dl/`, `work/` or `out/`.
