// Puts H.264 pictures into MP4 fragments, which browsers can play one by one.
#ifndef APPS_CAMERA_DETECT_SRC_MP4_H_
#define APPS_CAMERA_DETECT_SRC_MP4_H_

#include <cstddef>
#include <cstdint>
#include <string>

constexpr uint32_t kMp4TicksPerSecond = 90000;

// One encoded picture, taken apart.
struct H264Picture {
  // `data` has start codes before each part, as the encoder writes it.
  H264Picture(const uint8_t* data, size_t size);

  std::string sps, pps;  // settings; only with key pictures
  std::string slices;    // each with its length in front, as in an MP4 file
  bool key = false;      // can be shown without any other picture
};

// The name of the codec for a browser, such as avc1.640033.
std::string CodecName(const std::string& sps);
// What must come before the first fragment.
std::string Mp4Header(const std::string& sps, const std::string& pps, int width,
                      int height);
// A fragment with one picture. `time` and `duration` are in ticks.
std::string Mp4Fragment(uint32_t number, uint64_t time, uint32_t duration,
                        const H264Picture& picture);

#endif  // APPS_CAMERA_DETECT_SRC_MP4_H_
