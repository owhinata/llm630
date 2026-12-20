// YOLO11 and YOLO26 object detection on the NPU.
#ifndef APPS_CAMERA_DETECT_SRC_YOLO_H_
#define APPS_CAMERA_DETECT_SRC_YOLO_H_

#include <ax_engine_api.h>
#include <ax_global_type.h>

#include <memory>
#include <string>
#include <vector>

#include "sdk.h"

struct Detection {
  const char* name;  // of the class, as long as the Yolo exists
  float score;
  float left, top, right, bottom;  // shares of the image's size
};

class Yolo {
 public:
  // For pictures with these proportions. A model with other classes than the 80
  // of COCO has their names in the file `path` + ".names", one per line.
  Yolo(const std::string& path, int width, int height);
  ~Yolo();
  Yolo(const Yolo&) = delete;
  Yolo& operator=(const Yolo&) = delete;

  // Where the picture must be before Detect: the part of the model's input
  // that has the picture's proportions. The rest is gray.
  const AX_VIDEO_FRAME_T& input() const { return frame_; }
  std::vector<Detection> Detect(float threshold);
  // The names of the classes
  const std::vector<std::string>& names() const { return names_; }

 private:
  struct Head {
    int stride;
    const Buffer *boxes, *scores;  // the same one for YOLO11
  };
  void Open(const std::string& path, int width, int height);
  void OpenHeads(const AX_ENGINE_IO_INFO_T& info);
  void ReadNames(const std::string& path);

  AX_ENGINE_HANDLE handle_ = nullptr;
  int size_ = 0;  // of the model's square input
  AX_VIDEO_FRAME_T frame_ = {};
  int left_ = 0, top_ = 0;
  std::unique_ptr<Buffer> input_;
  std::vector<std::unique_ptr<Buffer>> outputs_;
  std::vector<Head> heads_;
  std::vector<std::string> names_;
  bool yolo26_ = false;
  AX_ENGINE_IO_BUFFER_T input_io_ = {};
  std::vector<AX_ENGINE_IO_BUFFER_T> output_io_;
  AX_ENGINE_IO_T io_ = {};
};

#endif  // APPS_CAMERA_DETECT_SRC_YOLO_H_
