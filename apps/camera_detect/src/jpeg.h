// Compresses pictures with the hardware JPEG encoder.
#ifndef APPS_CAMERA_DETECT_SRC_JPEG_H_
#define APPS_CAMERA_DETECT_SRC_JPEG_H_

#include <ax_global_type.h>

#include <cstdint>
#include <vector>

#include "sdk.h"

class JpegEncoder {
 public:
  JpegEncoder(int max_width, int max_height);
  ~JpegEncoder();
  JpegEncoder(const JpegEncoder&) = delete;
  JpegEncoder& operator=(const JpegEncoder&) = delete;

  std::vector<uint8_t> Encode(const AX_VIDEO_FRAME_T& picture);

 private:
  Buffer output_;
};

#endif  // APPS_CAMERA_DETECT_SRC_JPEG_H_
