#include "yolo.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {

constexpr int kBins = 16;      // YOLO11: numbers for each side of the box
constexpr int kYolo26Box = 4;  // YOLO26: one distance for each side
constexpr float kOverlap = 0.45f, kYolo26Overlap = 0.6f;
constexpr uint8_t kPadding = 114;

// A cell of an output stands for this many pixels of the input.
constexpr int kStrides[] = {8, 16, 32};

const char* const kCoco[] = {"person",        "bicycle",      "car",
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
                                 " is not a YOLO11 or YOLO26 detection model");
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
  }
  OpenHeads(*info);
  if (heads_.empty()) throw wrong;
  ReadNames(path + ".names");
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

// The names of the outputs depend on how the model was made, so look at the
// shapes: 1, rows, columns, values.
void Yolo::OpenHeads(const AX_ENGINE_IO_INFO_T& info) {
  std::vector<Head> heads;
  size_t classes = 0;
  for (const int stride : kStrides) {
    const int cells = size_ / stride;
    Head head = {stride, nullptr, nullptr};
    for (AX_U32 i = 0; i < info.nOutputSize; ++i) {
      const AX_ENGINE_IOMETA_T& out = info.pOutputs[i];
      if (out.nShapeSize != 4 || out.pShape[1] != cells ||
          out.pShape[2] != cells ||
          out.nSize != cells * cells * out.pShape[3] * sizeof(float))
        continue;
      const Buffer* buffer = outputs_[i].get();
      size_t found = out.pShape[3];
      if (info.nOutputSize == std::size(kStrides) && found > 4 * kBins) {
        head.boxes = head.scores = buffer;
        found -= 4 * kBins;
      } else if (info.nOutputSize != 2 * std::size(kStrides)) {
        return;
      } else if (i % 2 == 0 && found == kYolo26Box) {
        // The boxes come before the scores: a model can have 4 classes.
        head.boxes = buffer;
        continue;
      } else {
        head.scores = buffer;
      }
      if (classes && found != classes) return;
      classes = found;
    }
    if (!head.boxes || !head.scores) return;
    heads.push_back(head);
  }
  yolo26_ = heads[0].boxes != heads[0].scores;
  names_.resize(classes);
  heads_ = heads;
}

void Yolo::ReadNames(const std::string& path) {
  std::ifstream file(path);
  if (!file && names_.size() == std::size(kCoco)) {
    std::copy(std::begin(kCoco), std::end(kCoco), names_.begin());
    return;
  }
  for (size_t i = 0; i < names_.size(); ++i) {
    if (!std::getline(file, names_[i]))
      names_[i] = "class " + std::to_string(i);
  }
}

std::vector<Detection> Yolo::Detect(float threshold) {
  CHECK_AX(AX_ENGINE_RunSync(handle_, &io_));

  // Compare before the sigmoid, so that only candidates need it.
  const float limit = std::log(threshold / (1 - threshold));
  std::vector<Detection> found;
  for (const Head& h : heads_) {
    const int classes = names_.size();
    const int box_values = yolo26_ ? kYolo26Box : 4 * kBins;
    h.boxes->Invalidate(h.boxes->size());
    if (yolo26_) h.scores->Invalidate(h.scores->size());
    const float* box = reinterpret_cast<const float*>(h.boxes->data());
    const float* scores = reinterpret_cast<const float*>(h.scores->data());
    if (!yolo26_) scores += box_values;
    const int box_step = yolo26_ ? box_values : box_values + classes;
    const int score_step = yolo26_ ? classes : box_step;
    const int cells = size_ / h.stride;
    for (int i = 0; i < cells * cells;
         ++i, box += box_step, scores += score_step) {
      const float* best = std::max_element(scores, scores + classes);
      if (*best < limit) continue;
      const float x = i % cells + 0.5f, y = i / cells + 0.5f;
      const auto place = [&h](float value, int offset, int length) {
        return std::clamp((value * h.stride - offset) / length, 0.0f, 1.0f);
      };
      float side[4];  // from the cell to the left, top, right and bottom
      for (int k = 0; k < 4; ++k)
        side[k] = yolo26_ ? box[k] : Distance(box + k * kBins);
      Detection d;
      d.name = names_[best - scores].c_str();
      d.score = 1 / (1 + std::exp(-*best));
      d.left = place(x - side[0], left_, frame_.u32Width);
      d.top = place(y - side[1], top_, frame_.u32Height);
      d.right = place(x + side[2], left_, frame_.u32Width);
      d.bottom = place(y + side[3], top_, frame_.u32Height);
      found.push_back(d);
    }
  }

  // Keep the best of the boxes that show the same object. YOLO26 learns to give
  // only one, but sometimes gives two, mostly with low scores. They overlap by
  // more than its boxes of neighbours do, which a lower limit would remove.
  const float most = yolo26_ ? kYolo26Overlap : kOverlap;
  std::sort(
      found.begin(), found.end(),
      [](const Detection& a, const Detection& b) { return a.score > b.score; });
  std::vector<Detection> kept;
  for (const Detection& d : found) {
    const bool seen =
        std::any_of(kept.begin(), kept.end(), [&](const Detection& k) {
          return k.name == d.name && Overlap(k, d) > most;
        });
    if (!seen) kept.push_back(d);
  }
  return kept;
}
