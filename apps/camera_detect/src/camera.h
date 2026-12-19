// Raw frames from the SC850SL on the 6.18 kernel.
#ifndef APPS_CAMERA_DETECT_SRC_CAMERA_H_
#define APPS_CAMERA_DETECT_SRC_CAMERA_H_

#include <cstddef>
#include <cstdint>
#include <vector>

class Camera {
 public:
  // Dies with a message if there is no camera.
  Camera();
  ~Camera();
  Camera(const Camera&) = delete;
  Camera& operator=(const Camera&) = delete;

  int width() const { return width_; }
  int height() const { return height_; }
  int stride() const { return stride_; }

  // Waits for a frame and returns the newest one. It stays valid until the next
  // call. The memory is not cached: copy from it in large pieces.
  const uint8_t* Next();
  // Frames that the camera has sent up to the one that Next returned.
  uint32_t sequence() const { return sequence_; }

  // In lines of the sensor (30 fps) and in 1/64.
  void SetExposure(int lines, int gain);

 private:
  struct Buffer {
    void* data;
    size_t size;
  };
  bool Dequeue(int timeout_ms);
  void Enqueue(int index);

  int video_ = -1;
  int sensor_ = -1;
  int width_ = 0;
  int height_ = 0;
  int stride_ = 0;
  std::vector<Buffer> buffers_;
  int current_ = -1;
  uint32_t sequence_ = 0;
};

#endif  // APPS_CAMERA_DETECT_SRC_CAMERA_H_
