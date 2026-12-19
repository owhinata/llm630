#include "yolo.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int kBins = 16;
constexpr int kClasses = 80;
constexpr int kValues = 4 * kBins + kClasses;
constexpr float kOverlap = 0.45f;
constexpr uint8_t kPadding = 114;

struct Head {
  const char* name;
  int stride;
};
constexpr Head kHeads[] = {{"/model.23/Concat_output_0", 8},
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

Yolo::Yolo(NpuRuntime* runtime, const std::string& path)
    : model_(runtime->Load(path)) {
  size_ = std::lround(std::sqrt(model_->Find(0, "images").size / 3));
  for (const Head& h : kHeads) {
    const size_t cells = size_ / h.stride;
    if (model_->Find(0, h.name).size != cells * cells * kValues * sizeof(float))
      Die(path + " is not a YOLO11 detection model for COCO");
  }
}

std::vector<Detection> Yolo::Detect(const Image& image, float threshold) {
  if (image.width > size_ || image.height > size_)
    Die("the image is too large for the model");
  const Tensor& input = model_->Find(0, "images");
  const int left = (size_ - image.width) / 2;
  const int top = (size_ - image.height) / 2;
  memset(input.data, kPadding, input.size);
  for (int y = 0; y < image.height; ++y)
    memcpy(input.data + 3 * ((top + y) * size_ + left),
           &image.rgb[3 * y * image.width], 3 * image.width);
  model_->Flush(input, 0, input.size);
  const int error = model_->Run(0);
  if (error) Die(std::string("the NPU failed: ") + strerror(-error));

  // Compare before the sigmoid, so that only candidates need it.
  const float limit = std::log(threshold / (1 - threshold));
  std::vector<Detection> found;
  for (const Head& h : kHeads) {
    const Tensor& out = model_->Find(0, h.name);
    model_->Invalidate(out, out.size);
    const float* v = reinterpret_cast<const float*>(out.data);
    const int cells = size_ / h.stride;
    for (int i = 0; i < cells * cells; ++i, v += kValues) {
      const float* scores = v + 4 * kBins;
      const float* best = std::max_element(scores, scores + kClasses);
      if (*best < limit) continue;
      const float x = i % cells + 0.5f, y = i / cells + 0.5f;
      const auto place = [&](float value, int offset, int length) {
        return std::clamp((value * h.stride - offset) / length, 0.0f, 1.0f);
      };
      Detection d;
      d.label = best - scores;
      d.score = 1 / (1 + std::exp(-*best));
      d.left = place(x - Distance(v), left, image.width);
      d.top = place(y - Distance(v + kBins), top, image.height);
      d.right = place(x + Distance(v + 2 * kBins), left, image.width);
      d.bottom = place(y + Distance(v + 3 * kBins), top, image.height);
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
