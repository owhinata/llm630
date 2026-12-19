#include "yolo.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {

constexpr int kBins = 16;
constexpr int kClasses = 80;
constexpr int kValues = 4 * kBins + kClasses;
constexpr float kOverlap = 0.45f;
constexpr uint8_t kPadding = 114;

constexpr struct {
  const char* name;
  int stride;
} kHeads[] = {{"/model.23/Concat_output_0", 8},
              {"/model.23/Concat_1_output_0", 16},
              {"/model.23/Concat_2_output_0", 32}};

const char* const kLabels[kClasses] = {
    "person",        "bicycle",      "car",
    "motorcycle",    "airplane",     "bus",
    "train",         "truck",        "boat",
    "traffic light", "fire hydrant", "stop sign",
    "parking meter", "bench",        "bird",
    "cat",           "dog",          "horse",
    "sheep",         "cow",          "elephant",
    "bear",          "zebra",        "giraffe",
    "backpack",      "umbrella",     "handbag",
    "tie",           "suitcase",     "frisbee",
    "skis",          "snowboard",    "sports ball",
    "kite",          "baseball bat", "baseball glove",
    "skateboard",    "surfboard",    "tennis racket",
    "bottle",        "wine glass",   "cup",
    "fork",          "knife",        "spoon",
    "bowl",          "banana",       "apple",
    "sandwich",      "orange",       "broccoli",
    "carrot",        "hot dog",      "pizza",
    "donut",         "cake",         "chair",
    "couch",         "potted plant", "bed",
    "dining table",  "toilet",       "tv",
    "laptop",        "mouse",        "remote",
    "keyboard",      "cell phone",   "microwave",
    "oven",          "toaster",      "sink",
    "refrigerator",  "book",         "clock",
    "vase",          "scissors",     "teddy bear",
    "hair drier",    "toothbrush"};

// The distance from a cell to one side of the box: the mean of a distribution.
float Distance(const float* bins) {
  const float top = *std::max_element(bins, bins + kBins);
  float sum = 0, mean = 0;
  for (int i = 0; i < kBins; ++i) {
    const float p = std::exp(bins[i] - top);
    sum += p;
    mean += i * p;
  }
  return mean / sum;
}

float Overlap(const Detection& a, const Detection& b) {
  const float w = std::min(a.right, b.right) - std::max(a.left, b.left);
  const float h = std::min(a.bottom, b.bottom) - std::max(a.top, b.top);
  if (w <= 0 || h <= 0) return 0;
  const float both = w * h;
  return both / ((a.right - a.left) * (a.bottom - a.top) +
                 (b.right - b.left) * (b.bottom - b.top) - both);
}

}  // namespace

const char* LabelName(int label) { return kLabels[label]; }

Yolo::Yolo(const std::string& path, int width, int height) {
  try {
    Open(path, width, height);
  } catch (...) {
    if (handle_) AX_ENGINE_DestroyHandle(handle_);
    throw;
  }
}

Yolo::~Yolo() { AX_ENGINE_DestroyHandle(handle_); }

void Yolo::Open(const std::string& path, int width, int height) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> model((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());
  if (model.empty()) throw std::runtime_error("cannot read " + path);
  CHECK_AX(AX_ENGINE_CreateHandle(&handle_, model.data(), model.size()));
  CHECK_AX(AX_ENGINE_CreateContext(handle_));
  AX_ENGINE_IO_INFO_T* info = nullptr;
  CHECK_AX(AX_ENGINE_GetIOInfo(handle_, &info));

  const std::runtime_error wrong(path +
                                 " is not a YOLO11 detection model for COCO");
  if (info->nInputSize != 1) throw wrong;
  size_ = std::lround(std::sqrt(info->pInputs[0].nSize / 3));
  if (size_ % 32 ||
      info->pInputs[0].nSize != static_cast<AX_U32>(3 * size_ * size_))
    throw wrong;
  input_ = std::make_unique<Buffer>(info->pInputs[0].nSize, false);
  memset(input_->data(), kPadding, input_->size());
  for (AX_U32 i = 0; i < info->nOutputSize; ++i) {
    const AX_ENGINE_IOMETA_T& out = info->pOutputs[i];
    outputs_.push_back(std::make_unique<Buffer>(out.nSize, true));
    AX_ENGINE_IO_BUFFER_T io = {};
    io.phyAddr = outputs_[i]->address();
    io.pVirAddr = outputs_[i]->data();
    io.nSize = out.nSize;
    output_io_.push_back(io);
    for (const auto& h : kHeads) {
      const size_t cells = size_ / h.stride;
      if (strcmp(h.name, out.pName) == 0 &&
          out.nSize == cells * cells * kValues * sizeof(float))
        heads_.push_back({h.stride, outputs_[i].get()});
    }
  }
  if (heads_.size() != std::size(kHeads)) throw wrong;
  input_io_.phyAddr = input_->address();
  input_io_.pVirAddr = input_->data();
  input_io_.nSize = input_->size();
  io_.pInputs = &input_io_;
  io_.nInputSize = 1;
  io_.pOutputs = output_io_.data();
  io_.nOutputSize = output_io_.size();

  // The hardware needs even numbers.
  const int longest = std::max(width, height);
  frame_.u32Width = width * size_ / longest / 2 * 2;
  frame_.u32Height = height * size_ / longest / 2 * 2;
  left_ = (size_ - frame_.u32Width) / 2;
  top_ = (size_ - frame_.u32Height) / 2;
  // Red has the lowest address: the SDK names the order from the highest one.
  frame_.enImgFormat = AX_FORMAT_BGR888;
  frame_.u32PicStride[0] = size_;
  frame_.u64PhyAddr[0] = input_->address() + 3 * (top_ * size_ + left_);
  frame_.u32FrameSize = 3 * size_ * frame_.u32Height;
}

std::vector<Detection> Yolo::Detect(float threshold) {
  CHECK_AX(AX_ENGINE_RunSync(handle_, &io_));

  // Compare before the sigmoid, so that only candidates need it.
  const float limit = std::log(threshold / (1 - threshold));
  std::vector<Detection> found;
  for (const Head& h : heads_) {
    h.output->Invalidate(h.output->size());
    const float* v = reinterpret_cast<const float*>(h.output->data());
    const int cells = size_ / h.stride;
    for (int i = 0; i < cells * cells; ++i, v += kValues) {
      const float* scores = v + 4 * kBins;
      const float* best = std::max_element(scores, scores + kClasses);
      if (*best < limit) continue;
      const float x = i % cells + 0.5f, y = i / cells + 0.5f;
      const auto place = [&h](float value, int offset, int length) {
        return std::clamp((value * h.stride - offset) / length, 0.0f, 1.0f);
      };
      Detection d;
      d.label = best - scores;
      d.score = 1 / (1 + std::exp(-*best));
      d.left = place(x - Distance(v), left_, frame_.u32Width);
      d.top = place(y - Distance(v + kBins), top_, frame_.u32Height);
      d.right = place(x + Distance(v + 2 * kBins), left_, frame_.u32Width);
      d.bottom = place(y + Distance(v + 3 * kBins), top_, frame_.u32Height);
      found.push_back(d);
    }
  }

  // Keep the best of the boxes that show the same object.
  std::sort(
      found.begin(), found.end(),
      [](const Detection& a, const Detection& b) { return a.score > b.score; });
  std::vector<Detection> kept;
  for (const Detection& d : found) {
    const bool seen =
        std::any_of(kept.begin(), kept.end(), [&d](const Detection& k) {
          return k.label == d.label && Overlap(k, d) > kOverlap;
        });
    if (!seen) kept.push_back(d);
  }
  return kept;
}
