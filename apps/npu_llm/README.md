# npu_llm

Runs Qwen2.5 0.5B on the NPU under the [6.18 kernel](../../kernel/6.18/README.md), with the open
driver `/dev/onekvm-ax-npu`. It does not use Axera's libraries and does not run on the stock kernel.

**Tested 2026-12-19:** four prompts (36 to 198 tokens), 270 generated tokens. Every token and the scores of the
whole vocabulary are identical to Axera's engine on the stock kernel.

| | Stock 4.19, Axera's engine | 6.18, this program |
|---|---|---|
| First token, up to 128 tokens in | 353-374 ms | 346-372 ms |
| Generation | 10.7-11.0 tokens/s | 11.0-11.1 tokens/s |

Both columns use `llm.cc`; only the NPU runtime differs. M5Stack's own LLM service was not measured.

## Build

The toolchain and the driver's header come from the kernel build: run `kernel/build.sh` and
`kernel/6.18/build.sh prepare` first.

```bash
cmake -S apps/npu_llm -B build/npu_llm -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/aarch64-toolchain.cmake
cmake --build build/npu_llm
```

## Run

Copy `build/npu_llm/npu_llm`, `src/encode.py` and the module `onekvm_ax630c_npu.ko` to the board. The models are
already there.

```bash
insmod onekvm_ax630c_npu.ko
M=/opt/m5stack/data/qwen2.5-0.5B-prefill-20e
python3 encode.py $M/qwen.tiktoken "What is the capital of Japan?" | ./npu_llm $M
```

`--max N` limits the answer (default 256 tokens). `--tokens` prints token numbers and a hash of the scores.

## Limits

- Always takes the most probable token. Each input line is a new conversation.
- Only the first 128 tokens are read as a block. Each further one takes as long as a generated one:
  198 tokens take 6.5 s.
- At most 1023 tokens, question and answer together.
