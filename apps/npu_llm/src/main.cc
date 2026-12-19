// Reads conversations from standard input, one per line, as token numbers.
// Prints the model's answer as text, or as token numbers with --tokens.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "llm.h"
#include "npu_model.h"

namespace {

constexpr int kEndOfText = 151643;
constexpr int kEndOfTurn = 151645;  // <|im_end|>

double Seconds() {
  return std::chrono::duration<double>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::string DecodeBase64(const std::string& in) {
  static const char kDigits[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  uint32_t bits = 0;
  int count = 0;
  for (char c : in) {
    const char* digit = strchr(kDigits, c);
    if (c == '=' || !digit) break;
    bits = bits << 6 | static_cast<uint32_t>(digit - kDigits);
    count += 6;
    if (count >= 8) {
      count -= 8;
      out += static_cast<char>(bits >> count & 0xff);
    }
  }
  return out;
}

// Each line of qwen.tiktoken is the text of a token in base64 and its number.
std::vector<std::string> ReadVocabulary(const std::string& path) {
  std::ifstream file(path);
  std::vector<std::string> words;
  std::string text;
  size_t number;
  while (file >> text >> number) {
    if (number >= words.size()) words.resize(number + 1);
    words[number] = DecodeBase64(text);
  }
  if (words.empty()) Die("cannot read " + path);
  return words;
}

// FNV-1a, to compare the scores of two runtimes.
uint64_t Hash(const void* data, size_t size) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  uint64_t h = 0xcbf29ce484222325;
  for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3;
  return h;
}

}  // namespace

int main(int argc, char** argv) {
  std::string directory;
  bool print_tokens = false;
  int max_new = 256;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--tokens") {
      print_tokens = true;
    } else if (arg == "--max" && i + 1 < argc) {
      max_new = atoi(argv[++i]);
    } else if (directory.empty() && arg[0] != '-') {
      directory = arg;
    } else {
      directory.clear();
      break;
    }
  }
  if (directory.empty()) {
    fprintf(stderr, "usage: %s [--tokens] [--max N] MODEL_DIR < tokens\n",
            argv[0]);
    return 2;
  }
  const std::vector<std::string> words =
      ReadVocabulary(directory + "/qwen.tiktoken");
  double start = Seconds();
  const std::unique_ptr<NpuRuntime> runtime = OpenNpu();
  Llm llm(runtime.get(), directory);
  fprintf(stderr, "loaded in %.1f s\n", Seconds() - start);

  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::vector<int> tokens;
    for (int t; in >> t;) tokens.push_back(t);
    if (tokens.empty()) continue;
    if (static_cast<int>(tokens.size()) > llm.max_tokens())
      Die("the conversation is too long");
    llm.Reset();
    start = Seconds();
    int next = llm.Feed(tokens);
    const double first = Seconds() - start;
    int count = 0;
    start = Seconds();
    while (true) {
      ++count;
      if (print_tokens) {
        printf("%d %016llx\n", next,
               static_cast<unsigned long long>(  // NOLINT(runtime/int)
                   Hash(llm.scores(), 2 * llm.vocabulary_size())));
      }
      if (next == kEndOfTurn || next == kEndOfText || count >= max_new ||
          llm.position() >= llm.max_tokens())
        break;
      if (!print_tokens && next < static_cast<int>(words.size()))
        fwrite(words[next].data(), 1, words[next].size(), stdout);
      fflush(stdout);
      next = llm.Feed({next});
    }
    const double rest = Seconds() - start;
    printf("\n");
    fflush(stdout);
    fprintf(stderr, "%zu tokens in, first token %.0f ms, %.1f tokens/s\n",
            tokens.size(), first * 1e3, count > 1 ? (count - 1) / rest : 0.0);
  }
  return 0;
}
