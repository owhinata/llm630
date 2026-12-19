// Finds objects in the camera's picture with YOLO11n on the NPU.
#include <ax_ivps_api.h>
#include <signal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "camera.h"
#include "jpeg.h"
#include "sdk.h"
#include "video.h"
#include "viewer.h"
#include "yolo.h"

namespace {

// The picture for the browser and the file. The model's is made from it.
constexpr int kViewWidth = 1280;
constexpr int kViewHeight = 720;
constexpr int kTimeoutMs = 2000;

// A signal would interrupt the SDK's calls, which then fail. So the signals
// that stop the program are blocked, and the loop asks for them.
sigset_t StopSignals() {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGINT);
  sigaddset(&set, SIGTERM);
  return set;
}

bool StopRequested() {
  static const sigset_t set = StopSignals();
  const timespec now = {};
  return sigtimedwait(&set, nullptr, &now) > 0;
}

double Milliseconds() {
  return std::chrono::duration<double, std::milli>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct Options {
  std::string model, save, tuning, address = "127.0.0.1";
  int port = 0;
  int64_t frames = -1;
  float threshold = 0.45f;
};

// Draws a green frame into an NV12 picture.
void DrawBox(const Detection& d, uint8_t* picture) {
  constexpr int kThickness = 4;
  const auto place = [](float share, int size) {
    return std::clamp(static_cast<int>(share * size) & ~1, 0, size);
  };
  const int x0 = place(d.left, kViewWidth), x1 = place(d.right, kViewWidth);
  const int y0 = place(d.top, kViewHeight), y1 = place(d.bottom, kViewHeight);
  const auto fill = [picture](int left, int top, int right, int bottom) {
    for (int y = top; y < bottom; ++y) {
      memset(picture + y * kViewWidth + left, 149, right - left);
      uint8_t* colour = picture + (kViewHeight + y / 2) * kViewWidth;
      for (int x = left; x < right; x += 2) {
        colour[x] = 43;
        colour[x + 1] = 21;
      }
    }
  };
  if (x0 >= x1 || y0 >= y1) return;
  fill(x0, y0, x1, std::min(y0 + kThickness, y1));
  fill(x0, std::max(y1 - kThickness, y0), x1, y1);
  fill(x0, y0, std::min(x0 + kThickness, x1), y1);
  fill(std::max(x1 - kThickness, x0), y0, x1, y1);
}

void Print(uint64_t frame, const std::vector<Detection>& found) {
  printf("%llu", static_cast<unsigned long long>(frame));  // NOLINT
  for (const Detection& d : found)
    printf("  %s %.2f [%d %d %d %d]", LabelName(d.label), d.score,
           static_cast<int>(d.left * Camera::kWidth),
           static_cast<int>(d.top * Camera::kHeight),
           static_cast<int>(d.right * Camera::kWidth),
           static_cast<int>(d.bottom * Camera::kHeight));
  printf("\n");
  fflush(stdout);
}

void Run(const Options& options) {
  const Sdk sdk(Camera::Pools());
  // One for this loop and one that the encoder is giving back.
  const PicturePool views(kViewWidth, kViewHeight,
                          VideoEncoder::kMaxWaiting + 2);
  Yolo yolo(options.model, kViewWidth, kViewHeight);
  AX_VIDEO_FRAME_T input = yolo.input();
  std::unique_ptr<JpegEncoder> jpeg;
  if (!options.save.empty())
    jpeg = std::make_unique<JpegEncoder>(kViewWidth, kViewHeight);
  std::unique_ptr<Viewer> viewer;
  std::unique_ptr<VideoEncoder> video;
  if (options.port) {
    viewer = std::make_unique<Viewer>(options.address, options.port, kViewWidth,
                                      kViewHeight);
    video = std::make_unique<VideoEncoder>(
        kViewWidth, kViewHeight,
        [&viewer](const uint8_t* data, size_t size, uint64_t time,
                  const std::vector<Detection>& found) {
          viewer->Show(data, size, time, found);
        });
  }
  Camera camera(options.tuning);

  AX_IVPS_CROP_RESIZE_ATTR_T resize = {};
  resize.tAspectRatio.eMode = AX_IVPS_ASPECT_RATIO_STRETCH;
  double scale_ms = 0, detect_ms = 0, start = 0;
  uint64_t first = 0, last = 0;
  int64_t count = 0;
  bool stop = false;
  while (!stop && count != options.frames) {
    AX_IMG_INFO_T picture = {};
    if (!camera.Get(&picture, kTimeoutMs))
      throw std::runtime_error("the camera sends no pictures");
    const double t0 = Milliseconds();
    last = picture.tFrameInfo.stVFrame.u64SeqNum;
    AX_VIDEO_FRAME_T view_frame = views.Get();
    view_frame.u64PTS = picture.tFrameInfo.stVFrame.u64PTS;
    const AX_S32 scaled = AX_IVPS_CropResizeVpp(&picture.tFrameInfo.stVFrame,
                                                &view_frame, &resize);
    camera.Release(picture);
    Check(scaled, "AX_IVPS_CropResizeVpp");
    CHECK_AX(AX_IVPS_CropResizeTdp(&view_frame, &input, &resize));
    const double t1 = Milliseconds();
    const std::vector<Detection> found = yolo.Detect(options.threshold);
    const double t2 = Milliseconds();
    if (viewer && viewer->watched()) {
      if (viewer->TakeKeyRequest()) video->RequestKey();
      video->Send(view_frame, found);
    }
    if (!count) {
      first = last;
      start = t0;
    }
    ++count;
    scale_ms += t1 - t0;
    detect_ms += t2 - t1;
    Print(last, found);
    stop = StopRequested();
    if (!options.save.empty() && (stop || count == options.frames)) {
      for (const Detection& d : found) DrawBox(d, views.Data(view_frame));
      const std::vector<uint8_t> data = jpeg->Encode(view_frame);
      std::ofstream file(options.save, std::ios::binary);
      file.write(reinterpret_cast<const char*>(data.data()), data.size());
      if (!file) throw std::runtime_error("cannot write " + options.save);
    }
    views.Release(view_frame);
  }
  if (count > 1) {
    fprintf(stderr,
            "%lld frames, %.1f per second, %lld skipped; scaling %.1f ms, "
            "detection %.1f ms\n",
            static_cast<long long>(count),  // NOLINT(runtime/int)
            (count - 1) * 1e3 / (Milliseconds() - start),
            static_cast<long long>(last - first + 1 - count),  // NOLINT
            scale_ms / count, detect_ms / count);
  }
}

[[noreturn]] void Usage(const char* name) {
  fprintf(stderr,
          "usage: %s [options] yolo11n.axmodel\n"
          "  --frames N       stop after N frames\n"
          "  --threshold T    lowest score, 0 to 1 (default 0.45)\n"
          "  --save FILE      save the last frame with its boxes (JPEG)\n"
          "  --tuning FILE    settings of the ISP for this camera\n"
          "  --port N         show the picture on http://127.0.0.1:N/\n"
          "  --address A      let other computers see it at this address of "
          "the board\n                   (0.0.0.0: all); there is no password\n"
          "Prints for each frame its number and the objects: name, score and\n"
          "[left top right bottom] in pixels of the %dx%d picture.\n",
          name, Camera::kWidth, Camera::kHeight);
  exit(2);
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg[0] != '-' && o.model.empty()) {
      o.model = arg;
      continue;
    }
    if (i + 1 == argc) Usage(argv[0]);
    const char* value = argv[++i];
    if (arg == "--frames") {
      o.frames = atoll(value);
    } else if (arg == "--threshold") {
      o.threshold = atof(value);
    } else if (arg == "--save") {
      o.save = value;
    } else if (arg == "--tuning") {
      o.tuning = value;
    } else if (arg == "--port") {
      o.port = atoi(value);
    } else if (arg == "--address") {
      o.address = value;
    } else {
      Usage(argv[0]);
    }
  }
  if (o.port < 0 || o.port > 65535 || o.model.empty() || !o.frames ||
      !(o.threshold > 0 && o.threshold < 1))
    Usage(argv[0]);
  // All threads inherit this.
  const sigset_t set = StopSignals();
  pthread_sigmask(SIG_BLOCK, &set, nullptr);
  try {
    Run(o);
  } catch (const std::exception& e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
  }
  return 0;
}
