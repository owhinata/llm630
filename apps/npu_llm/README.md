# npu_llm

Runs Qwen2.5 0.5B on the NPU under [our kernel](../../kernel/7.3/README.md), with
Axera's drivers and SDK.

**Tested 2026-12-20, with Linux 6.18:** four prompts (36 to 198 tokens), 270 generated tokens. Every token and the scores of the
whole vocabulary are identical to Axera's engine on the stock kernel.

| | Stock 4.19 | 6.18 |
|---|---|---|
| First token, up to 128 tokens in | 353-374 ms | 350-376 ms |
| Generation | 10.7-11.0 tokens/s | 10.6-11.0 tokens/s |

Loading the model takes 12 s. M5Stack's own LLM service was not measured.

## Build and run

Needs Axera's SDK once: put it in `kernel/7.3/dl/` as the [top README](../../README.md#build) says and run `kernel/7.3/build.sh sdk`.
[Build and run an app](../../README.md#build-and-run-an-app) explains the commands.

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/npu_llm -B build/npu_llm
llm630 cmake --build build/npu_llm --target run
```

`run` copies the app to `/home/debian/work/npu_llm`, with the model of the stock system (780 MB) when there is none,
and asks for the capital of Japan. For other questions, on the board:

```bash
M=qwen2.5-0.5B-prefill-20e
python3 encode.py $M/qwen.tiktoken "What is the capital of Japan?" | ./npu_llm $M
```

`--max N` limits the answer (default 256 tokens). `--tokens` prints token numbers and a hash of the scores.

## Limits

- Always takes the most probable token. Each input line is a new conversation.
- Only the first 128 tokens are read as a block. Each further one takes as long as a generated one:
  198 tokens take 6.6 s.
- At most 1023 tokens, question and answer together.
