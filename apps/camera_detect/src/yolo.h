// YOLO11 object detection on the NPU.
#ifndef APPS_CAMERA_DETECT_SRC_YOLO_H_
#define APPS_CAMERA_DETECT_SRC_YOLO_H_

#include <memory>
#include <string>
#include <vector>

#include "isp.h"
#include "npu_model.h"

struct Detection {
  int label;
  float score;
  float left, top, right, bottom;  // shares of the image's size
};

// The name of a COCO class.
const char* LabelName(int label);

class Yolo {
 public:
  Yolo(NpuRuntime* runtime, const std::string& path);
  // The image must fit into the model's input; the rest becomes gray.
  std::vector<Detection> Detect(const Image& image, float threshold);

 private:
  std::unique_ptr<NpuModel> model_;
  int size_ = 0;
};

#endif  // APPS_CAMERA_DETECT_SRC_YOLO_H_
