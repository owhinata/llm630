#include "faces.h"

#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <utility>

namespace {

constexpr int kCanvas = 1000;  // side of the drawing, scaled down later
// Sides of the largest and the smallest prepared face. Each is 1/sqrt(2) of the
// one before.
constexpr int kLargest = 640, kSmallest = 16;
constexpr float kDisc = 0.78f;    // diameter of the head in it, without hair
constexpr float kCenter = 0.54f;  // height of the head's centre in it
// The detected box is enlarged by this on each side.
constexpr float kMargin = 0.1f;
// Small heads move by more than their size, so the tracker sees larger boxes.
constexpr float kGrow = 2;
// Pictures that a head stays covered after it was last detected
constexpr int kHold = 5;

using Colour = cv::Scalar;  // red, green, blue, opacity
Colour Rgb(int r, int g, int b) { return Colour(r, g, b, 255); }
const Colour kInk = Rgb(60, 42, 40);
const Colour kWhite = Rgb(255, 255, 255);

struct Point {
  float x, y;
};

// Draws with coordinates from the centre of the head, whose radius is 100.
// Angles are in degrees, clockwise from the right.
class Pen {
 public:
  Pen() : image_(kCanvas, kCanvas, CV_8UC4, Colour(0, 0, 0, 0)) {}

  void Oval(float x, float y, float rx, float ry, const Colour& fill,
            float line = 4) {
    if (line) Ellipse(x, y, rx, ry, 0, 360, kInk, cv::FILLED);
    Ellipse(x, y, rx - line, ry - line, 0, 360, fill, cv::FILLED);
  }
  void Plain(float x, float y, float rx, float ry, const Colour& fill) {
    Oval(x, y, rx, ry, fill, 0);
  }
  // The line is inside of the oval.
  void Arc(float x, float y, float rx, float ry, int from, int to,
           float line = 5, const Colour& colour = kInk) {
    Ellipse(x, y, rx - line / 2, ry - line / 2, from, to, colour, Width(line));
  }
  // The oval's part on one side of the line between two of its points
  void Part(float x, float y, float rx, float ry, int from, int to,
            const Colour& fill) {
    std::vector<cv::Point> edge;
    cv::ellipse2Poly(At(x, y), cv::Size(Width(rx), Width(ry)), 0, from, to, 2,
                     edge);
    cv::fillPoly(image_, std::vector<std::vector<cv::Point>>{edge}, fill);
  }
  void Polygon(const std::vector<Point>& points, const Colour& fill,
               float line = 4) {
    std::vector<std::vector<cv::Point>> edge(1);
    for (const Point& p : points) edge[0].push_back(At(p.x, p.y));
    cv::fillPoly(image_, edge, fill);
    cv::polylines(image_, edge, true, kInk, Width(line));
  }
  void Line(Point a, Point b, float line) {
    cv::line(image_, At(a.x, a.y), At(b.x, b.y), kInk, Width(line));
  }
  void Block(float x, float y, float rx, float ry, float round,
             const Colour& fill, float line = 4) {
    Rounded(x, y, rx, ry, round, kInk);
    Rounded(x, y, rx - line, ry - line, round - line, fill);
  }
  void Eyes(float y, float rx = 9, float ry = 13) {
    for (const float x : {-36, 36}) {
      Plain(x, y, rx, ry, kInk);
      Plain(x + 3, y - 5, rx / 3, ry / 3, kWhite);
    }
  }
  void Cheeks(const Colour& colour, float y) {
    for (const float x : {-58, 58}) Plain(x, y, 15, 10, colour);
  }

  // Y, U, V and opacity; the colours are multiplied with the opacity.
  cv::Mat Done() const {
    cv::Mat small, out;
    cv::resize(image_, small, cv::Size(kLargest, kLargest), 0, 0,
               cv::INTER_AREA);
    // BT.601, 16 to 235
    const cv::Matx44f yuv(.2568f, .5041f, .0979f, 16 / 255.f,     //
                          -.1482f, -.2910f, .4392f, 128 / 255.f,  //
                          .4392f, -.3678f, -.0714f, 128 / 255.f,  //
                          0, 0, 0, 1);
    cv::transform(small, out, yuv);
    return out;
  }

 private:
  static constexpr float kScale = kCanvas * kDisc / 200;
  static int Width(float w) { return std::lround(w * kScale); }
  static cv::Point At(float x, float y) {
    return cv::Point(std::lround(kCanvas / 2 + x * kScale),
                     std::lround(kCanvas * kCenter + y * kScale));
  }
  void Ellipse(float x, float y, float rx, float ry, int from, int to,
               const Colour& colour, int line) {
    cv::ellipse(image_, At(x, y), cv::Size(Width(rx), Width(ry)), 0, from, to,
                colour, line);
  }
  void Rounded(float x, float y, float rx, float ry, float round,
               const Colour& fill) {
    cv::rectangle(image_, At(x - rx + round, y - ry),
                  At(x + rx - round, y + ry), fill, cv::FILLED);
    cv::rectangle(image_, At(x - rx, y - ry + round),
                  At(x + rx, y + ry - round), fill, cv::FILLED);
    for (const float cx : {x - rx + round, x + rx - round})
      for (const float cy : {y - ry + round, y + ry - round})
        Ellipse(cx, cy, round, round, 0, 360, fill, cv::FILLED);
  }

  cv::Mat image_;
};

cv::Mat ShortHair() {
  Pen p;
  const Colour skin = Rgb(255, 219, 184), hair = Rgb(112, 72, 48);
  for (const float x : {-98, 98}) p.Oval(x, 12, 16, 20, skin);
  p.Oval(0, 0, 100, 100, skin);
  p.Part(0, -4, 103, 103, 194, 346, hair);
  p.Polygon({{-99, -32},
             {-70, -8},
             {-48, -36},
             {-20, -10},
             {6, -38},
             {34, -10},
             {56, -36},
             {76, -10},
             {99, -32}},
            hair, 1);
  p.Eyes(16);
  p.Cheeks(Rgb(255, 168, 150), 44);
  p.Part(0, 44, 26, 26, 0, 180, Rgb(190, 62, 62));
  return p.Done();
}

cv::Mat TwinBuns() {
  Pen p;
  const Colour skin = Rgb(240, 190, 148), hair = Rgb(48, 40, 66);
  for (const float x : {-74, 74}) p.Oval(x, -84, 34, 34, hair);
  p.Oval(0, 0, 100, 100, skin);
  p.Part(0, -4, 103, 103, 200, 340, hair);
  for (const float x : {-36, 36}) p.Arc(x, 18, 15, 13, 190, 350, 7);
  p.Cheeks(Rgb(240, 130, 120), 40);
  p.Arc(0, 38, 22, 18, 20, 160, 6);
  return p.Done();
}

cv::Mat Glasses() {
  Pen p;
  const Colour skin = Rgb(198, 140, 100), hair = Rgb(236, 190, 80);
  const Colour frame = Rgb(40, 90, 150);
  for (const Point& c : std::vector<Point>{
           {-88, -42}, {-58, -78}, {-18, -96}, {26, -94}, {64, -72}, {90, -38}})
    p.Oval(c.x, c.y, 33, 31, hair);
  p.Oval(0, 4, 98, 96, skin);
  for (const Point& c :
       std::vector<Point>{{-60, -62}, {-22, -74}, {20, -74}, {58, -62}})
    p.Plain(c.x, c.y, 28, 24, hair);
  p.Eyes(10, 8, 11);
  for (const float x : {-38, 38}) p.Arc(x, 10, 29, 27, 0, 360, 6, frame);
  p.Arc(0, 12, 11, 8, 190, 350, 6, frame);
  p.Arc(0, 44, 28, 18, 15, 165, 6);
  return p.Done();
}

cv::Mat Cat() {
  Pen p;
  const Colour fur = Rgb(250, 190, 104);
  for (const float s : {-1, 1}) {
    p.Polygon({{s * 92, -28}, {s * 84, -122}, {s * 22, -90}}, fur);
    p.Polygon({{s * 78, -56}, {s * 74, -98}, {s * 44, -82}}, Rgb(255, 204, 196),
              1);
  }
  p.Oval(0, 0, 100, 100, fur);
  for (const float x : {-22, 0, 22}) p.Plain(x, -76, 5, 16, Rgb(206, 130, 56));
  p.Eyes(2, 11, 16);
  p.Plain(0, 28, 9, 6, Rgb(222, 104, 110));
  for (const float x : {-11, 11}) p.Arc(x, 34, 11, 11, 10, 170);
  for (const float s : {-1, 1}) {
    p.Line({s * 46, 26}, {s * 90, 16}, 3);
    p.Line({s * 46, 36}, {s * 90, 38}, 3);
    p.Line({s * 46, 46}, {s * 90, 60}, 3);
  }
  return p.Done();
}

cv::Mat Bear() {
  Pen p;
  const Colour fur = Rgb(160, 108, 76), light = Rgb(238, 212, 180);
  for (const float x : {-72, 72}) {
    p.Oval(x, -76, 33, 33, fur);
    p.Plain(x, -76, 17, 17, light);
  }
  p.Oval(0, 0, 100, 100, fur);
  p.Plain(0, 38, 42, 33, light);
  p.Eyes(-6);
  p.Plain(0, 24, 15, 10, kInk);
  p.Arc(0, 34, 17, 18, 20, 160);
  return p.Done();
}

cv::Mat Robot() {
  Pen p;
  p.Line({0, -92}, {0, -116}, 6);
  p.Oval(0, -120, 12, 12, Rgb(240, 92, 84));
  for (const float x : {-100, 100})
    p.Block(x, 6, 14, 28, 6, Rgb(120, 140, 160));
  p.Block(0, 2, 98, 94, 34, Rgb(172, 200, 216));
  p.Block(0, -8, 74, 36, 18, Rgb(40, 58, 78));
  for (const float x : {-36, 36}) p.Plain(x, -8, 17, 17, Rgb(112, 236, 220));
  p.Block(0, 58, 42, 15, 6, Rgb(250, 250, 250));
  for (const float x : {-21, 0, 21}) p.Line({x, 45}, {x, 71}, 3);
  return p.Done();
}

// Where the picture's pixels from `from` to `to` are in a face of `size`, which
// is shown in `side` pixels from `start` on. From offset 0 to size - 1.
std::vector<int> Steps(int from, int to, int start, int side, int size) {
  std::vector<int> steps;
  for (int i = from; i < to; ++i)
    steps.push_back((2LL * (i - start) + 1) * size / (2LL * side));
  return steps;
}

// Puts the face on a plane with `kValues` values per pixel. Takes the nearest
// pixel of the face, which has about the right size, so that nothing has to be
// scaled for each picture.
template <int kValues>
void Blend(const cv::Mat& face, int x, int y, int side, cv::Mat* plane) {
  const cv::Rect r =
      cv::Rect(x, y, side, side) & cv::Rect(0, 0, plane->cols, plane->rows);
  if (r.empty()) return;
  const std::vector<int> columns =
      Steps(r.x, r.x + r.width, x, side, face.cols);
  const std::vector<int> rows = Steps(r.y, r.y + r.height, y, side, face.rows);
  for (int row = 0; row < r.height; ++row) {
    uint8_t* to = plane->ptr<uint8_t>(r.y + row, r.x);
    const uint16_t* line = face.ptr<uint16_t>(rows[row]);
    for (const int column : columns) {
      const uint16_t* from = line + column * (kValues + 1);
      const uint32_t rest = from[kValues];
      // Most pixels are outside of the face or hide the picture completely.
      if (rest == 0) {
        for (int i = 0; i < kValues; ++i) to[i] = from[i] >> 8;
      } else if (rest < 256) {
        for (int i = 0; i < kValues; ++i) to[i] = (to[i] * rest + from[i]) >> 8;
      }
      to += kValues;
    }
  }
}

// The smallest prepared face that is not smaller than `side`, or the largest
const cv::Mat& Choose(const std::vector<cv::Mat>& faces, int side) {
  size_t i = 0;
  while (i + 1 < faces.size() && faces[i + 1].cols >= side) ++i;
  return faces[i];
}

}  // namespace

Faces::Faces(int width, int height, float threshold)
    : width_(width), height_(height), tracker_(threshold) {
  for (const cv::Mat& drawing :
       {ShortHair(), Cat(), TwinBuns(), Robot(), Glasses(), Bear()}) {
    Face face;
    for (float size = kLargest; size >= kSmallest; size /= std::sqrt(2.0f)) {
      const int side = std::lround(size);
      cv::Mat small;
      cv::resize(drawing, small, cv::Size(side, side), 0, 0, cv::INTER_AREA);
      std::vector<cv::Mat> planes;
      cv::split(small, planes);
      for (int i = 0; i < 4; ++i)
        planes[i].convertTo(planes[i], CV_16U, i < 3 ? 256 : 256 / 255.0);
      planes[3] = 256 - planes[3];
      cv::Mat bright, colour;
      cv::merge(std::vector<cv::Mat>{planes[0], planes[3]}, bright);
      cv::merge(std::vector<cv::Mat>{planes[1], planes[2], planes[3]}, colour);
      face.bright.push_back(bright);
      face.colour.push_back(colour);
    }
    faces_.push_back(face);
  }
}

void Faces::Update(const std::vector<Detection>& heads) {
  std::vector<Box> boxes;
  for (const Detection& d : heads) {
    const float x = (d.left + d.right) / 2 * width_;
    const float y = (d.top + d.bottom) / 2 * height_;
    const float w = (d.right - d.left) / 2 * width_ * kGrow;
    const float h = (d.bottom - d.top) / 2 * height_ * kGrow;
    boxes.push_back({x - w, y - h, x + w, y + h, d.score});
  }
  tracker_.Update(boxes);

  places_.clear();
  for (Track& t : tracker_.tracks()) {
    if (t.missed > kHold) continue;
    if (t.face < 0) t.face = seen_++ % faces_.size();
    // The size comes from the filter, so that the face does not pulsate. The
    // place does not: the filter falls behind a head that turns round.
    const Box size = t.Predicted();
    const Box& at = t.missed ? size : t.box();
    const float side =
        std::max(size.right - size.left, size.bottom - size.top) / kGrow *
        (1 + 2 * kMargin) / kDisc;
    // Even numbers, because one colour value stands for 2x2 pixels
    const int even = 2 * std::max<int>(std::lround(side / 2), 1);
    const float x = (at.left + at.right) / 2, y = (at.top + at.bottom) / 2;
    places_.push_back(
        {t.face, even, 2 * static_cast<int>(std::floor((x - even / 2) / 2)),
         2 * static_cast<int>(std::floor((y - even * kCenter) / 2))});
  }
  // The nearest heads are the largest. They come last.
  std::sort(places_.begin(), places_.end(),
            [](const Place& a, const Place& b) { return a.side < b.side; });
}

void Faces::Draw(uint8_t* picture) {
  cv::Mat bright(height_, width_, CV_8UC1, picture);
  cv::Mat colour(height_ / 2, width_ / 2, CV_8UC2, picture + width_ * height_);
  for (const Place& p : places_) {
    const Face& face = faces_[p.face];
    const int half = p.side / 2;
    Blend<1>(Choose(face.bright, p.side), p.x, p.y, p.side, &bright);
    Blend<2>(Choose(face.colour, half), p.x / 2, p.y / 2, half, &colour);
  }
}
