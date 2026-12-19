#!/usr/bin/env python3
"""Turns questions into Qwen2.5 chat prompts as token numbers, for npu_llm.

usage: encode.py qwen.tiktoken "question" ["question" ...]
Each question becomes one line. Needs the regex module.
"""
import base64
import sys

import regex

SPLIT = regex.compile(
    r"(?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?\p{L}+|\p{N}|"
    r" ?[^\s\p{L}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+")
IM_START, IM_END = 151644, 151645
SYSTEM = 'You are Qwen, created by Alibaba Cloud. You are a helpful assistant.'


def read_ranks(path):
    with open(path, 'rb') as f:
        return {base64.b64decode(word): int(number)
                for word, number in (line.split() for line in f if line.strip())}


def encode(text, ranks):
    tokens = []
    for piece in SPLIT.findall(text):
        parts = [bytes([b]) for b in piece.encode()]
        while len(parts) > 1:
            pairs = [(ranks.get(parts[i] + parts[i + 1], len(ranks)), i)
                     for i in range(len(parts) - 1)]
            rank, i = min(pairs)
            if rank == len(ranks):
                break
            parts[i:i + 2] = [parts[i] + parts[i + 1]]
        tokens += [ranks[p] for p in parts]
    return tokens


def main():
    ranks = read_ranks(sys.argv[1])
    newline = encode('\n', ranks)
    for question in sys.argv[2:]:
        tokens = []
        for role, text in (('system', SYSTEM), ('user', question)):
            tokens += [IM_START] + encode(role + '\n' + text, ranks)
            tokens += [IM_END] + newline
        tokens += [IM_START] + encode('assistant\n', ranks)
        print(*tokens)


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main()
