// A Qwen2.5 language model that Pulsar2 compiled to one .axmodel per layer.
#ifndef APPS_NPU_LLM_SRC_LLM_H_
#define APPS_NPU_LLM_SRC_LLM_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "npu_model.h"

class Llm {
 public:
  // The directory has qwen2_p128_l<n>_together.axmodel, qwen2_post.axmodel and
  // model.embed_tokens.weight.bfloat16.bin.
  Llm(NpuRuntime* runtime, const std::string& directory);
  ~Llm();
  Llm(const Llm&) = delete;
  Llm& operator=(const Llm&) = delete;

  // Forgets the conversation.
  void Reset();
  // Adds tokens to the conversation and returns the most probable next token.
  int Feed(const std::vector<int>& tokens);

  int position() const { return position_; }
  int max_tokens() const { return max_tokens_; }
  int vocabulary_size() const { return vocabulary_size_; }
  // The scores of all tokens after Feed, as bfloat16.
  const uint16_t* scores() const;

 private:
  void Prefill(const int* tokens, int count);
  void Decode(int token);
  const uint8_t* Embedding(int token) const;
  void ComputeScores(const uint8_t* hidden);

  std::vector<std::unique_ptr<NpuModel>> layers_;
  std::unique_ptr<NpuModel> post_;
  const uint8_t* embeddings_ = nullptr;
  size_t embeddings_size_ = 0;
  size_t hidden_size_ = 0;  // bytes
  size_t cache_row_ = 0;    // bytes of one token in K_cache and V_cache
  int prefill_size_ = 0;
  int max_tokens_ = 0;
  int vocabulary_size_ = 0;
  int position_ = 0;
};

#endif  // APPS_NPU_LLM_SRC_LLM_H_
