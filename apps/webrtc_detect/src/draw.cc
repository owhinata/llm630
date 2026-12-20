#include "draw.h"

#include <algorithm>
#include <cstdio>
#include <opencv2/imgproc.hpp>

namespace {

constexpr int kFont = cv::FONT_HERSHEY_SIMPLEX;

// Green, bright enough for black text
const cv::Scalar kBrightness(149);
const cv::Scalar kColour(43, 21);
const cv::Scalar kBlack(16);

}  // namespace

void Draw(const std::vector<Detection>& found, int width, int height,
          uint8_t* picture) {
  // One colour value stands for 2x2 pixels, so everything has even numbers.
  cv::Mat bright(height, width, CV_8UC1, picture);
  cv::Mat colour(height / 2, width / 2, CV_8UC2, picture + width * height);
  const auto fill = [&](cv::Rect r, const cv::Scalar& y, const cv::Scalar& c) {
    r &= cv::Rect(0, 0, width, height);
    if (r.empty()) return;
    cv::rectangle(bright, r, y, cv::FILLED);
    cv::rectangle(colour, cv::Rect(r.tl() / 2, r.br() / 2), c, cv::FILLED);
  };
  const auto even = [](float share, int size) {
    return std::clamp(static_cast<int>(share * size), 0, size) & ~1;
  };
  const int line = std::max(2, height / 360 & ~1);
  const double scale = height / 1200.0;
  const int text_line = std::max(1, height / 600);
  for (const Detection& d : found) {
    const int x0 = even(d.left, width), x1 = even(d.right, width);
    const int y0 = even(d.top, height), y1 = even(d.bottom, height);
    if (x0 >= x1 || y0 >= y1) continue;
    const int w = x1 - x0, h = y1 - y0;
    for (const cv::Rect& r :
         {cv::Rect(x0, y0, w, line), cv::Rect(x0, y1 - line, w, line),
          cv::Rect(x0, y0, line, h), cv::Rect(x1 - line, y0, line, h)})
      fill(r, kBrightness, kColour);

    char text[64];
    snprintf(text, sizeof(text), "%s %.0f%%", d.name, d.score * 100);
    int below = 0;
    const cv::Size size =
        cv::getTextSize(text, kFont, scale, text_line, &below);
    const int box = (size.height + below + 2 * line + 1) & ~1;
    const int top = std::max(0, y0 - box);
    fill({x0, top, (size.width + 2 * line + 1) & ~1, box}, kBrightness,
         kColour);
    cv::putText(bright, text, {x0 + line, top + line + size.height}, kFont,
                scale, kBlack, text_line, cv::LINE_AA);
  }
}
