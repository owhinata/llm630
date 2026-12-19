// YOLO11 object detection on the NPU.
#ifndef APPS_CAMERA_DETECT_SRC_YOLO_H_
#define APPS_CAMERA_DETECT_SRC_YOLO_H_

#include <ax_engine_api.h>
#include <ax_global_type.h>

#include <memory>
#include <string>
#include <vector>

#include "sdk.h"

struct Detection {
  int label;
  float score;
  float left, top, right, bottom;  // shares of the image's size
};

// The name of a COCO class.
const char* LabelName(int label);

class Yolo {
 public:
  // For pictures with these proportions.
  Yolo(const std::string& path, int width, int height);
  ~Yolo();
  Yolo(const Yolo&) = delete;
  Yolo& operator=(const Yolo&) = delete;

  // Where the picture must be before Detect: the part of the model's input
  // that has the picture's proportions. The rest is gray.
  const AX_VIDEO_FRAME_T& input() const { return frame_; }
  std::vector<Detection> Detect(float threshold);

 private:
  struct Head {
    int stride;
    const Buffer* output;
  };
  void Open(const std::string& path, int width, int height);

  AX_ENGINE_HANDLE handle_ = nullptr;
  int size_ = 0;  // of the model's square input
  AX_VIDEO_FRAME_T frame_ = {};
  int left_ = 0, top_ = 0;
  std::unique_ptr<Buffer> input_;
  std::vector<std::unique_ptr<Buffer>> outputs_;
  std::vector<Head> heads_;
  AX_ENGINE_IO_BUFFER_T input_io_ = {};
  std::vector<AX_ENGINE_IO_BUFFER_T> output_io_;
  AX_ENGINE_IO_T io_ = {};
};

#endif  // APPS_CAMERA_DETECT_SRC_YOLO_H_
