// Turns raw Bayer frames into small colour images on the CPU.
#ifndef APPS_CAMERA_DETECT_SRC_ISP_H_
#define APPS_CAMERA_DETECT_SRC_ISP_H_

#include <array>
#include <cstdint>
#include <vector>

struct Image {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgb;
};

class Isp {
 public:
  Isp();
  // Takes 10-bit BGGR, packed from the lowest bit, and makes an image that is
  // smaller by step, a multiple of 4. Each pixel is the mean of two lines of
  // colour cells from its square, so no interpolation is necessary.
  void Convert(const uint8_t* raw, int width, int height, int stride, int step,
               Image* out);

  // Corrects the white balance and the exposure for the next frames from the
  // last converted one. Returns true if the exposure changed.
  bool Adapt();
  int exposure() const { return exposure_; }  // lines
  int gain() const { return gain_; }          // 1/64

 private:
  // Sums over pixels, with the black level removed.
  struct Statistics {
    double mean[3] = {};  // all that are not clipped
    double gray[3] = {};  // those that are nearly gray
    double level = 0;
    int grays = 0;
    int clipped = 0;
  };
  void ConvertRows(const uint8_t* raw, int stride, int step, int begin, int end,
                   Image* out, Statistics* stats) const;

  std::array<uint8_t, 1024> gamma_;
  // Of the last frame.
  std::array<float, 3> balance_mean_ = {};
  float brightness_ = 0;
  float clipped_ = 0;  // share of pixels
  std::array<float, 3> balance_ = {1.5f, 1.0f, 1.5f};
  bool balanced_ = false;
  int exposure_ = 1000;
  int gain_ = 64;
};

#endif  // APPS_CAMERA_DETECT_SRC_ISP_H_
