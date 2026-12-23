# npu_llm

This app runs the large language model (LLM) Qwen2.5 0.5B on the NPU. It uses Axera's drivers and SDK on the kernel of this system (Linux 7.3). The model is the one included in the stock system.

```mermaid
flowchart LR
  Q["Prompt"] --> ENC["encode.py<br>converts it to token IDs"]
  subgraph APP["npu_llm"]
    NPU["NPU<br>runs the model"] --> CPU["CPU<br>selects the token with the highest score"]
    CPU -- "the selected token is the next input" --> NPU
  end
  ENC --> NPU
  CPU --> A["Generated text"]
```

`encode.py` converts the prompt to token IDs. `npu_llm` runs the model on the NPU to compute the scores of the whole vocabulary. Then it selects the token with the highest score on the CPU. It uses the selected token as the next input and repeats these steps. Generation ends when an end token is selected or when the number of tokens reaches a limit.

## Performance

Measured on 2026-12-20 on Linux 6.18 with four prompts (36 to 198 input tokens) and 270 generated tokens in total. Compared with Axera's inference engine on the stock kernel (Linux 4.19), every selected token was identical. The scores of the whole vocabulary, compared by their hash values, were also identical.

| Item | Stock kernel (4.19) | 6.18 |
|---|---|---|
| Time to first token (TTFT, input of up to 128 tokens) | 353-374 ms | 350-376 ms |
| Token generation speed | 10.7-11.0 tokens/s | 10.6-11.0 tokens/s |

In our measurement, loading the model took about 12 seconds. We did not measure M5Stack's LLM service, so there is no comparison with it. We have not measured the performance again on Linux 7.3, but the three tests of the app passed on 7.3.10 (2026-12-24).

## Build and run

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/npu_llm -B build/npu_llm
llm630 cmake --build build/npu_llm --target run
```

`run` transfers the app to `/home/debian/work/npu_llm` on the board. If the model (780 MB) is not in that directory, `run` copies the model included in the stock system on the board. Then it runs `npu_llm` with a prompt that asks for the capital of Japan.

To enter other prompts, run the following commands on the board. `encode.py` converts the prompt to token IDs, and `npu_llm` reads the token IDs from standard input.

```bash
cd /home/debian/work/npu_llm
M=qwen2.5-0.5B-prefill-20e
python3 encode.py $M/qwen.tiktoken "What is the capital of Japan?" | ./npu_llm $M
```

| Option | Meaning |
|---|---|
| `--max N` | Maximum number of generated tokens (default 256) |
| `--tokens` | Prints the token IDs and a hash value of the scores of the whole vocabulary instead of the generated text |

## Limitations

- Token selection uses greedy decoding: the app always selects the token with the highest score.
- The app processes each line of standard input as an independent conversation. It does not carry over the conversation of earlier lines.
- The app processes only the first 128 tokens of the input as a block. It processes the rest of the input one token at a time, so each of these tokens takes as long as a generated token. In our measurement, an input of 198 tokens took 6.6 seconds until the first token.
- The input and the generated text together are limited to 1023 tokens.
