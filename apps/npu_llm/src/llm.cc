#include "llm.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr int kLayers = 24;
// The programs in each layer's file: one token with a cache of all earlier
// ones, and a block of tokens at the start. Tensor names of the second end in
// "_1".
constexpr int kDecode = 0;
constexpr int kPrefill = 1;
constexpr uint16_t kMasked = 0xc780;  // -65536 as bfloat16

void RunOrDie(NpuModel* model, int program) {
  const int error = model->Run(program);
  if (error) Die(std::string("the NPU failed: ") + strerror(-error));
}

void Write(NpuModel* model, const Tensor& t, size_t offset, const void* data,
           size_t size) {
  memcpy(t.data + offset, data, size);
  model->Flush(t, offset, size);
}

// Orders bfloat16 numbers (no NaN) as integers.
int32_t Key(uint16_t v) { return v & 0x8000 ? -(v & 0x7fff) : v; }

}  // namespace

Llm::Llm(NpuRuntime* runtime, const std::string& directory) {
  for (int i = 0; i < kLayers; ++i) {
    layers_.push_back(runtime->Load(directory + "/qwen2_p128_l" +
                                    std::to_string(i) + "_together.axmodel"));
    if (layers_.back()->num_programs() != 2)
      Die("a layer does not have two programs");
  }
  post_ = runtime->Load(directory + "/qwen2_post.axmodel");
  hidden_size_ = layers_[0]->Find(kDecode, "input").size;
  cache_row_ = layers_[0]->Find(kDecode, "K_cache_out").size;
  prefill_size_ = layers_[0]->Find(kPrefill, "indices_1").size / 4;
  max_tokens_ = layers_[0]->Find(kDecode, "K_cache").size / cache_row_;
  vocabulary_size_ = post_->Find(0, "output").size / 2;

  const std::string path =
      directory + "/model.embed_tokens.weight.bfloat16.bin";
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0 || fstat(fd, &st)) Die("cannot open " + path);
  embeddings_size_ = st.st_size;
  if (embeddings_size_ != vocabulary_size_ * hidden_size_)
    Die(path + " has a wrong size");
  void* data = mmap(nullptr, embeddings_size_, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (data == MAP_FAILED) Die("cannot map " + path);
  embeddings_ = static_cast<const uint8_t*>(data);

  // The prefill program never changes its positions and mask: each token sees
  // itself and the earlier ones.
  std::vector<uint32_t> indices(prefill_size_);
  std::vector<uint16_t> mask(prefill_size_ * prefill_size_, kMasked);
  for (int i = 0; i < prefill_size_; ++i) {
    indices[i] = i;
    std::fill_n(mask.begin() + i * prefill_size_, i + 1, 0);
  }
  for (auto& layer : layers_) {
    Write(layer.get(), layer->Find(kPrefill, "indices_1"), 0, indices.data(),
          indices.size() * 4);
    Write(layer.get(), layer->Find(kPrefill, "mask_1"), 0, mask.data(),
          mask.size() * 2);
  }
  Reset();
}

Llm::~Llm() { munmap(const_cast<uint8_t*>(embeddings_), embeddings_size_); }

void Llm::Reset() {
  position_ = 0;
  // The last element is the current token, the others are the cache.
  std::vector<uint16_t> mask(max_tokens_ + 1, kMasked);
  mask[max_tokens_] = 0;
  for (auto& layer : layers_)
    Write(layer.get(), layer->Find(kDecode, "mask"), 0, mask.data(),
          mask.size() * 2);
}

const uint16_t* Llm::scores() const {
  return reinterpret_cast<const uint16_t*>(post_->Find(0, "output").data);
}

const uint8_t* Llm::Embedding(int token) const {
  if (token < 0 || token >= vocabulary_size_) Die("bad token");
  return embeddings_ + token * hidden_size_;
}

int Llm::Feed(const std::vector<int>& tokens) {
  if (tokens.empty()) Die("no tokens");
  if (position_ + static_cast<int>(tokens.size()) > max_tokens_)
    Die("the conversation is too long");
  size_t done = 0;
  if (position_ == 0 && tokens.size() > 1) {
    done = std::min<size_t>(tokens.size(), prefill_size_);
    Prefill(tokens.data(), done);
  }
  for (; done < tokens.size(); ++done) Decode(tokens[done]);

  const uint16_t* s = scores();
  int best = 0;
  for (int i = 1; i < vocabulary_size_; ++i)
    if (Key(s[i]) > Key(s[best])) best = i;
  return best;
}

void Llm::Prefill(const int* tokens, int count) {
  std::vector<uint8_t> hidden(prefill_size_ * hidden_size_, 0);
  for (int i = 0; i < count; ++i)
    memcpy(&hidden[i * hidden_size_], Embedding(tokens[i]), hidden_size_);
  std::vector<uint16_t> visible(count, 0);
  for (auto& layer : layers_) {
    NpuModel* m = layer.get();
    Write(m, m->Find(kPrefill, "input_1"), 0, hidden.data(), hidden.size());
    RunOrDie(m, kPrefill);
    for (const char* name : {"K_cache", "V_cache"}) {
      const Tensor& out = m->Find(kPrefill, std::string(name) + "_out_1");
      m->Invalidate(out, count * cache_row_);
      Write(m, m->Find(kDecode, name), 0, out.data, count * cache_row_);
    }
    Write(m, m->Find(kDecode, "mask"), 0, visible.data(), count * 2);
    const Tensor& out = m->Find(kPrefill, "output_1");
    m->Invalidate(out, out.size);
    memcpy(hidden.data(), out.data, out.size);
  }
  position_ = count;
  ComputeScores(&hidden[(count - 1) * hidden_size_]);
}

void Llm::Decode(int token) {
  const uint8_t* hidden = Embedding(token);
  const uint32_t index = position_;
  const uint16_t visible = 0;
  for (auto& layer : layers_) {
    NpuModel* m = layer.get();
    Write(m, m->Find(kDecode, "input"), 0, hidden, hidden_size_);
    Write(m, m->Find(kDecode, "indices"), 0, &index, sizeof(index));
    RunOrDie(m, kDecode);
    for (const char* name : {"K_cache", "V_cache"}) {
      const Tensor& out = m->Find(kDecode, std::string(name) + "_out");
      m->Invalidate(out, out.size);
      Write(m, m->Find(kDecode, name), position_ * cache_row_, out.data,
            cache_row_);
    }
    Write(m, m->Find(kDecode, "mask"), position_ * 2, &visible,
          sizeof(visible));
    const Tensor& out = m->Find(kDecode, "output");
    m->Invalidate(out, out.size);
    hidden = out.data;
  }
  ++position_;
  ComputeScores(hidden);
}

void Llm::ComputeScores(const uint8_t* hidden) {
  Write(post_.get(), post_->Find(0, "input"), 0, hidden, hidden_size_);
  RunOrDie(post_.get(), 0);
  const Tensor& out = post_->Find(0, "output");
  post_->Invalidate(out, out.size);
}
