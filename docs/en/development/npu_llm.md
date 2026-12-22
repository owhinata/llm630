# npu_llm

This app runs the language model Qwen2.5 0.5B on the NPU. It uses Axera's drivers and SDK on Linux 6.18. It uses the model of the stock system.

```mermaid
flowchart LR
  Q["Text of the question"] --> ENC["encode.py<br>turns it into token numbers"]
  ENC --> LLM["npu_llm<br>chooses the next token on the NPU"]
  LLM -- "repeats, one token at a time" --> LLM
  LLM --> A["Text of the answer"]
```

## Performance

Tested 2026-12-20 with four questions (36 to 198 tokens) and 270 generated tokens. Every token and the scores of the whole vocabulary are identical to Axera's engine on the stock kernel.

| | Stock 4.19 | 6.18 |
|---|---|---|
| First token (up to 128 tokens in) | 353-374 ms | 350-376 ms |
| Generation | 10.7-11.0 tokens/s | 10.6-11.0 tokens/s |

Loading the model takes 12 seconds. There is no comparison with M5Stack's LLM service.

## Build and run

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/npu_llm -B build/npu_llm
llm630 cmake --build build/npu_llm --target run
```

`run` sends the app to `/home/debian/work/npu_llm`. If the model (780 MB) is not there, it copies it from the stock system. Then it asks for the capital of Japan.

For other questions, do this on the board.

```bash
cd /home/debian/work/npu_llm
M=qwen2.5-0.5B-prefill-20e
python3 encode.py $M/qwen.tiktoken "What is the capital of Japan?" | ./npu_llm $M
```

| Option | Meaning |
|---|---|
| `--max N` | Limit for the length of the answer (default 256 tokens) |
| `--tokens` | Prints the token numbers and a hash of the scores |

## Limits

- It always takes the most probable token. Each input line is a new conversation.
- Only the first 128 tokens are read as a block. Each further token takes as long as a generated one. An input of 198 tokens took 6.6 seconds.
- At most 1023 tokens, question and answer together.
