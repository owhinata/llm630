// Finds objects in the camera's picture with YOLO11n on the NPU.
#include <signal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "camera.h"
#include "isp.h"
#include "npu_model.h"
#include "yolo.h"

namespace {

constexpr int kWidth = 3840;
constexpr int kHeight = 2160;
constexpr int kStride = kWidth * 10 / 8;
constexpr int kDetectStep = 12;  // 320x180
constexpr int kSaveStep = 4;     // 960x540
// A new exposure is in the picture two frames after it was set. One more is
// for the frame that the sensor was sending.
constexpr unsigned kSettleFrames = 3;

volatile sig_atomic_t g_stop = 0;
void Stop(int) { g_stop = 1; }

double Milliseconds() {
  return std::chrono::duration<double, std::milli>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void DrawBox(const Detection& d, Image* image) {
  constexpr int kThickness = 2;
  const int x0 = d.left * (image->width - 1), x1 = d.right * (image->width - 1);
  const int y0 = d.top * (image->height - 1),
            y1 = d.bottom * (image->height - 1);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      if (x - x0 >= kThickness && x1 - x >= kThickness &&
          y - y0 >= kThickness && y1 - y >= kThickness)
        continue;
      uint8_t* p = &image->rgb[3 * (y * image->width + x)];
      p[0] = 0;
      p[1] = 255;
      p[2] = 0;
    }
  }
}

void SaveBmp(const Image& image, const std::string& path) {
  const uint32_t row = (3 * image.width + 3) / 4 * 4;
  const uint32_t size = row * image.height;
  std::vector<uint8_t> file(54 + size);
  const auto put = [&file](int at, uint32_t value) {
    for (int i = 0; i < 4; ++i) file[at + i] = value >> (8 * i);
  };
  file[0] = 'B';
  file[1] = 'M';
  put(2, file.size());
  put(10, 54);
  put(14, 40);
  put(18, image.width);
  put(22, image.height);
  put(26, 1 | 24 << 16);
  put(34, size);
  for (int y = 0; y < image.height; ++y) {
    const uint8_t* from = &image.rgb[3 * (image.height - 1 - y) * image.width];
    uint8_t* to = &file[54 + y * row];
    for (int x = 0; x < image.width; ++x, from += 3, to += 3) {
      to[0] = from[2];
      to[1] = from[1];
      to[2] = from[0];
    }
  }
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(file.data()), file.size());
  if (!out) Die("cannot write " + path);
}

void Print(unsigned frame, const std::vector<Detection>& found) {
  printf("%u", frame);
  for (const Detection& d : found)
    printf("  %s %.2f [%d %d %d %d]", LabelName(d.label), d.score,
           static_cast<int>(d.left * kWidth), static_cast<int>(d.top * kHeight),
           static_cast<int>(d.right * kWidth),
           static_cast<int>(d.bottom * kHeight));
  printf("\n");
  fflush(stdout);
}

// Converts one raw frame again with the corrected colours, and saves it.
void Save(const uint8_t* raw, const std::vector<Detection>& found, Isp* isp,
          const std::string& path) {
  Image image;
  isp->Convert(raw, kWidth, kHeight, kStride, kSaveStep, &image);
  for (const Detection& d : found) DrawBox(d, &image);
  SaveBmp(image, path);
}

[[noreturn]] void Usage(const char* name) {
  fprintf(stderr,
          "usage: %s [options] yolo11n.axmodel\n"
          "  --frames N       stop after N frames\n"
          "  --threshold T    lowest score, 0 to 1 (default 0.45)\n"
          "  --save FILE      save the last frame with its boxes (BMP)\n"
          "  --raw FILE       use a raw frame from a file, not the camera\n"
          "Prints for each frame its number and the objects: name, score and\n"
          "[left top right bottom] in pixels of the %dx%d picture.\n",
          name, kWidth, kHeight);
  exit(2);
}

}  // namespace

int main(int argc, char** argv) {
  std::string model, save, raw_path;
  int64_t frames = -1;
  float threshold = 0.45f;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg[0] != '-' && model.empty()) {
      model = arg;
      continue;
    }
    if (i + 1 == argc) Usage(argv[0]);
    const char* value = argv[++i];
    if (arg == "--frames") {
      frames = atoll(value);
    } else if (arg == "--threshold") {
      threshold = atof(value);
    } else if (arg == "--save") {
      save = value;
    } else if (arg == "--raw") {
      raw_path = value;
    } else {
      Usage(argv[0]);
    }
  }
  if (model.empty() || !frames || !(threshold > 0 && threshold < 1))
    Usage(argv[0]);

  const std::unique_ptr<NpuRuntime> runtime = OpenNpu();
  Yolo yolo(runtime.get(), model);
  Isp isp;
  Image image;

  if (!raw_path.empty()) {
    std::ifstream file(raw_path, std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());
    if (raw.size() != static_cast<size_t>(kStride) * kHeight)
      Die(raw_path + " is not a raw frame");
    const uint8_t* data = reinterpret_cast<const uint8_t*>(raw.data());
    // Find the white balance first.
    for (int i = 0; i < 3; ++i) {
      isp.Convert(data, kWidth, kHeight, kStride, kDetectStep, &image);
      isp.Adapt();
    }
    isp.Convert(data, kWidth, kHeight, kStride, kDetectStep, &image);
    const std::vector<Detection> found = yolo.Detect(image, threshold);
    Print(0, found);
    if (!save.empty()) Save(data, found, &isp, save);
    return 0;
  }

  signal(SIGINT, Stop);
  signal(SIGTERM, Stop);
  Camera camera;
  if (camera.width() != kWidth || camera.height() != kHeight ||
      camera.stride() != kStride)
    Die("the camera has another picture size");
  camera.SetExposure(isp.exposure(), isp.gain());
  double convert_ms = 0, detect_ms = 0, start = 0;
  unsigned first = 0, last = 0, settled = 0;
  int64_t count = 0;
  while (!g_stop && count != frames) {
    const uint8_t* raw = camera.Next();
    const double t0 = Milliseconds();
    isp.Convert(raw, kWidth, kHeight, kStride, kDetectStep, &image);
    const double t1 = Milliseconds();
    const std::vector<Detection> found = yolo.Detect(image, threshold);
    const double t2 = Milliseconds();
    last = camera.sequence();
    if (!count) {
      first = last;
      settled = last + kSettleFrames;
      start = t0;
    }
    ++count;
    convert_ms += t1 - t0;
    detect_ms += t2 - t1;
    Print(last, found);
    if (static_cast<int>(last - settled) >= 0 && isp.Adapt()) {
      camera.SetExposure(isp.exposure(), isp.gain());
      settled = last + kSettleFrames;
    }
    if (!save.empty() && (g_stop || count == frames))
      Save(raw, found, &isp, save);
  }
  if (count > 1) {
    fprintf(stderr,
            "%lld frames, %.1f per second, %u skipped; colour %.1f ms, "
            "detection %.1f ms; exposure %d lines, gain %.1fx\n",
            static_cast<long long>(count),  // NOLINT(runtime/int)
            (count - 1) * 1e3 / (Milliseconds() - start),
            static_cast<unsigned>(last - first + 1 - count), convert_ms / count,
            detect_ms / count, isp.exposure(), isp.gain() / 64.0);
  }
  return 0;
}
