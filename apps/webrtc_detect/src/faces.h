// Puts a cartoon face over every head in NV12 pictures.
#ifndef APPS_WEBRTC_DETECT_SRC_FACES_H_
#define APPS_WEBRTC_DETECT_SRC_FACES_H_

#include <cstdint>
#include <map>
#include <opencv2/core.hpp>
#include <utility>
#include <vector>

#include "tracker.h"
#include "yolo.h"

// Everybody keeps the same face as long as the tracker follows them. A head
// that is missed for a few pictures stays covered. One that is never detected
// is not covered.
class Faces {
 public:
  // Ignore detections below this; those below `threshold` only extend tracks.
  static constexpr float kLowest = 0.1f;

  Faces(int width, int height, float threshold);

  // Must get the detections of every picture.
  void Update(const std::vector<Detection>& heads);
  // Covers the heads of the last Update(). The picture's rows follow each other
  // without gaps.
  void Draw(uint8_t* picture);

 private:
  // A face in one size. The colours are multiplied with the opacity.
  struct Sprite {
    cv::Mat bright, bright_rest;  // 16 bits; rest: 256 - opacity
    cv::Mat colour, colour_rest;  // two values for 2x2 pixels
  };
  struct Place {
    int face, side, x, y;
  };
  const Sprite& Get(int face, int side);

  const int width_, height_;
  Tracker tracker_;
  int seen_ = 0;
  std::vector<cv::Mat> drawings_;  // Y, U, V, opacity
  std::map<std::pair<int, int>, Sprite> sprites_;
  int pixels_ = 0;  // in sprites_
  std::vector<Place> places_;
};

#endif  // APPS_WEBRTC_DETECT_SRC_FACES_H_
