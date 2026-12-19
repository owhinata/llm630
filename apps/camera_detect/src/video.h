// Compresses pictures with the hardware H.264 encoder.
#ifndef APPS_CAMERA_DETECT_SRC_VIDEO_H_
#define APPS_CAMERA_DETECT_SRC_VIDEO_H_

#include <ax_global_type.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "yolo.h"

class VideoEncoder {
 public:
  // Gets each encoded picture with its time in microseconds and the objects
  // that were sent with it. Runs in a thread of the encoder.
  using Receiver =
      std::function<void(const uint8_t* data, size_t size, uint64_t time,
                         const std::vector<Detection>& found)>;
  // How many pictures the encoder may hold at once.
  static constexpr int kMaxWaiting = 4;

  VideoEncoder(int width, int height, Receiver receiver);
  ~VideoEncoder();
  VideoEncoder(const VideoEncoder&) = delete;
  VideoEncoder& operator=(const VideoEncoder&) = delete;

  // The picture must come from a PicturePool. The encoder keeps it as long as
  // it needs it. Drops the picture if too many wait.
  void Send(const AX_VIDEO_FRAME_T& picture,
            const std::vector<Detection>& found);
  // Makes the next picture one that can be shown without the earlier ones.
  void RequestKey();

 private:
  void Receive();

  const Receiver receiver_;
  std::mutex mutex_;
  std::deque<std::pair<uint64_t, std::vector<Detection>>> waiting_;
  std::atomic<bool> stop_{false};
  std::atomic<AX_S32> error_{0};
  std::thread thread_;
};

#endif  // APPS_CAMERA_DETECT_SRC_VIDEO_H_
