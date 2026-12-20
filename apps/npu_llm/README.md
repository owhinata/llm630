# npu_llm

Runs Qwen2.5 0.5B on the NPU under the [6.18 kernel](../../kernel/6.18/README.md#axeras-drivers), with
Axera's drivers and SDK.

**Tested 2026-12-20:** four prompts (36 to 198 tokens), 270 generated tokens. Every token and the scores of the
whole vocabulary are identical to Axera's engine on the stock kernel.

| | Stock 4.19 | 6.18 |
|---|---|---|
| First token, up to 128 tokens in | 353-374 ms | 350-376 ms |
| Generation | 10.7-11.0 tokens/s | 10.6-11.0 tokens/s |

Loading the model takes 12 s. M5Stack's own LLM service was not measured.

## Build

Put Axera's SDK in `kernel/6.18/dl/` as the kernel's README says. Then:

```bash
kernel/6.18/build.sh sdk    # once: headers and libraries of the SDK
apps/build.sh apps/npu_llm
```

It runs in Docker with Debian 13's GCC 14. Copy the directory `build/npu_llm/board` to the board. It has the
program and `encode.py`; the SDK's libraries are in [our Debian](../../rootfs/README.md).

## Run

The model is in the stock root file system, `/opt/m5stack/data`; copy it from there.

```bash
M=~/qwen2.5-0.5B-prefill-20e
python3 encode.py $M/qwen.tiktoken "What is the capital of Japan?" | ./npu_llm $M
```

`--max N` limits the answer (default 256 tokens). `--tokens` prints token numbers and a hash of the scores.

## Limits

- Always takes the most probable token. Each input line is a new conversation.
- Only the first 128 tokens are read as a block. Each further one takes as long as a generated one:
  198 tokens take 6.6 s.
- At most 1023 tokens, question and answer together.
