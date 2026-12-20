// Draws the detected objects into NV12 pictures.
#ifndef APPS_WEBRTC_DETECT_SRC_DRAW_H_
#define APPS_WEBRTC_DETECT_SRC_DRAW_H_

#include <cstdint>
#include <vector>

#include "yolo.h"

// The picture's rows follow each other without gaps.
void Draw(const std::vector<Detection>& found, int width, int height,
          uint8_t* picture);

#endif  // APPS_WEBRTC_DETECT_SRC_DRAW_H_
