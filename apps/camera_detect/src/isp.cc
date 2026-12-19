#include "isp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

#include "npu_model.h"

namespace {

constexpr int kBlack = 64;
constexpr int kWhite = 1023 - kBlack;
constexpr int kNearWhite = 900 - kBlack;

// Limits of the sensor at 30 fps.
constexpr int kMaxExposure = 2080;
constexpr int kMinExposure = 4;
constexpr int kMaxGain = 32 * 64;

// The mean brightness to aim for, of kWhite.
constexpr float kTarget = 0.18f;

// From the sensor's colours to sRGB's, after the white balance. Not calibrated:
// a moderate increase of the saturation.
constexpr float kColour[3][3] = {
    {1.50f, -0.40f, -0.10f}, {-0.25f, 1.45f, -0.20f}, {-0.05f, -0.45f, 1.50f}};

// Adds the two blue-or-red and the two green pixels of five bytes, for count
// groups of four pixels.
inline const uint8_t* AddGroups(const uint8_t* p, int count, uint32_t* even,
                                uint32_t* odd) {
  uint32_t e = 0, o = 0;
  for (int i = 0; i < count; ++i, p += 5) {
    uint32_t low;
    memcpy(&low, p, sizeof(low));
    e += (low & 0x3ff) + (low >> 20 & 0x3ff);
    o += (low >> 10 & 0x3ff) + (low >> 30 | static_cast<uint32_t>(p[4]) << 2);
  }
  *even += e;
  *odd += o;
  return p;
}

// Reads camera memory, which is not cached. Pairs of 128-bit registers are more
// than twice as fast as memcpy, whose loads are half as wide.
void CopyUncached(uint8_t* to, const uint8_t* from, size_t size) {
#ifdef __aarch64__
  for (; size >= 64; size -= 64) {
    asm volatile(
        "ldp q0, q1, [%1], #32\n"
        "ldp q2, q3, [%1], #32\n"
        "stp q0, q1, [%0], #32\n"
        "stp q2, q3, [%0], #32\n"
        : "+r"(to), "+r"(from)
        :
        : "v0", "v1", "v2", "v3", "memory");
  }
#endif
  memcpy(to, from, size);
}

}  // namespace

Isp::Isp() {
  for (size_t i = 0; i < gamma_.size(); ++i) {
    const float v = static_cast<float>(i) / (gamma_.size() - 1);
    const float s =
        v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
    gamma_[i] = static_cast<uint8_t>(std::lround(255 * s));
  }
}

void Isp::Convert(const uint8_t* raw, int width, int height, int stride,
                  int step, Image* out) {
  if (step < 4 || step % 4 || width < step || height < step)
    Die("bad image size");
  out->width = width / step;
  out->height = height / step;
  out->rgb.resize(3 * out->width * out->height);

  // One half for each CPU.
  Statistics total, other;
  const int middle = out->height / 2;
  std::thread helper([&] {
    ConvertRows(raw, stride, step, middle, out->height, out, &other);
  });
  ConvertRows(raw, stride, step, 0, middle, out, &total);
  helper.join();

  const int pixels = out->width * out->height;
  const bool enough = total.grays + other.grays > pixels / 20;
  for (int i = 0; i < 3; ++i)
    balance_mean_[i] =
        enough ? total.gray[i] + other.gray[i] : total.mean[i] + other.mean[i];
  brightness_ = (total.level + other.level) / pixels / kWhite;
  clipped_ = static_cast<float>(total.clipped + other.clipped) / pixels;
}

void Isp::ConvertRows(const uint8_t* raw, int stride, int step, int begin,
                      int end, Image* out, Statistics* stats) const {
  std::vector<uint8_t> lines(2 * stride);
  std::vector<uint32_t> sums;
  const int groups = step / 4;
  const uint32_t cells = 2 * 2 * groups;  // two lines of two cells each
  for (int y = begin; y < end; ++y) {
    sums.assign(3 * out->width, 0);
    for (int part = 0; part < 2; ++part) {
      // Lines 0 and 2 of 4, or 2 and 8 of 12: one in each half.
      const int line = y * step + part * step / 2 + step / 8 * 2;
      CopyUncached(lines.data(), raw + static_cast<size_t>(line) * stride,
                   2 * stride);
      const uint8_t* blue = lines.data();
      const uint8_t* red = blue + stride;
      for (int x = 0; x < out->width; ++x) {
        uint32_t* s = &sums[3 * x];
        blue = AddGroups(blue, groups, &s[2], &s[1]);
        red = AddGroups(red, groups, &s[1], &s[0]);
      }
    }
    uint8_t* q = &out->rgb[static_cast<size_t>(3) * y * out->width];
    for (int x = 0; x < out->width; ++x, q += 3) {
      const uint32_t* s = &sums[3 * x];
      const float scale = 1.0f / cells;
      float c[3] = {s[0] * scale - kBlack, s[1] * scale / 2 - kBlack,
                    s[2] * scale - kBlack};
      const float top = std::max({c[0], c[1], c[2]});
      stats->level += c[1];
      if (top > kNearWhite) {
        ++stats->clipped;
      } else if (c[1] > 8) {
        // Colours far from gray say nothing about the light.
        for (int i = 0; i < 3; ++i) stats->mean[i] += c[i];
        const float r = c[0] * balance_[0] / c[1];
        const float b = c[2] * balance_[2] / c[1];
        if (r > 0.6f && r < 1.6f && b > 0.6f && b < 1.6f) {
          ++stats->grays;
          for (int i = 0; i < 3; ++i) stats->gray[i] += c[i];
        }
      }
      // A clipped pixel stays white.
      for (int i = 0; i < 3; ++i)
        c[i] = std::clamp(c[i] * balance_[i], 0.0f, 1.0f * kWhite);
      for (int i = 0; i < 3; ++i) {
        const float v =
            kColour[i][0] * c[0] + kColour[i][1] * c[1] + kColour[i][2] * c[2];
        q[i] = gamma_[static_cast<int>(
            std::clamp(v * (1023.0f / kWhite), 0.0f, 1023.0f))];
      }
    }
  }
}

bool Isp::Adapt() {
  if (balance_mean_[0] > 0 && balance_mean_[1] > 0 && balance_mean_[2] > 0) {
    const float speed = balanced_ ? 0.2f : 1.0f;
    for (int i = 0; i < 3; i += 2) {
      const float wanted =
          std::clamp(balance_mean_[1] / balance_mean_[i], 0.8f, 4.0f);
      balance_[i] += speed * (wanted - balance_[i]);
    }
    balanced_ = true;
  }

  // Bright areas hide how much too bright they are, so go down faster.
  float ratio = kTarget / std::max(brightness_, 0.002f);
  if (clipped_ > 0.10f) ratio = std::min(ratio, 0.8f);
  if (ratio > 0.87f && ratio < 1.15f) return false;
  ratio = std::clamp(ratio, 0.25f, 4.0f);
  const float total =
      std::clamp(exposure_ * (gain_ / 64.0f) * ratio, 1.0f * kMinExposure,
                 kMaxExposure * (kMaxGain / 64.0f));
  const int exposure =
      std::clamp<int>(std::lround(total), kMinExposure, kMaxExposure);
  const int gain =
      std::clamp<int>(std::lround(64 * total / exposure), 64, kMaxGain);
  if (exposure == exposure_ && gain == gain_) return false;
  exposure_ = exposure;
  gain_ = gain;
  return true;
}
