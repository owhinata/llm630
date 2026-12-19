#include "camera.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <string>

#include "npu_model.h"

namespace {

// The capture driver's name for 10-bit BGGR, packed from the lowest bit.
constexpr uint32_t kFormat = v4l2_fourcc('B', 'G', 'A', 'L');
constexpr int kBuffers = 4;

void Ioctl(int fd, unsigned long request,  // NOLINT(runtime/int)
           void* argument, const char* what) {
  if (ioctl(fd, request, argument))
    Die(std::string("camera: ") + what + ": " + strerror(errno));
}

// Opens the /dev/<prefix>N whose driver gives it this name.
int OpenByName(const std::string& prefix, const std::string& name) {
  for (int i = 0; i < 16; ++i) {
    const std::string node = prefix + std::to_string(i);
    std::ifstream file("/sys/class/video4linux/" + node + "/name");
    std::string text;
    if (!std::getline(file, text) || text.compare(0, name.size(), name) != 0)
      continue;
    const int fd = open(("/dev/" + node).c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) Die("/dev/" + node + ": " + strerror(errno));
    return fd;
  }
  Die("no " + name + ": are the camera modules loaded?");
}

}  // namespace

Camera::Camera()
    : video_(OpenByName("video", "open_vin_capture")),
      sensor_(OpenByName("v4l-subdev", "sc850sl")) {
  v4l2_format format = {};
  format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  Ioctl(video_, VIDIOC_G_FMT, &format, "format");
  if (format.fmt.pix.pixelformat != kFormat) Die("camera: not a raw format");
  width_ = format.fmt.pix.width;
  height_ = format.fmt.pix.height;
  stride_ = format.fmt.pix.bytesperline;

  v4l2_requestbuffers request = {};
  request.count = kBuffers;
  request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  request.memory = V4L2_MEMORY_MMAP;
  Ioctl(video_, VIDIOC_REQBUFS, &request, "buffers");
  for (uint32_t i = 0; i < request.count; ++i) {
    v4l2_buffer buffer = {};
    buffer.index = i;
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    Ioctl(video_, VIDIOC_QUERYBUF, &buffer, "buffer");
    void* data = mmap(nullptr, buffer.length, PROT_READ, MAP_SHARED, video_,
                      buffer.m.offset);
    if (data == MAP_FAILED) Die("camera: cannot map a buffer");
    buffers_.push_back({data, buffer.length});
    Enqueue(i);
  }
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  Ioctl(video_, VIDIOC_STREAMON, &type, "start");
}

Camera::~Camera() {
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  ioctl(video_, VIDIOC_STREAMOFF, &type);
  for (const Buffer& b : buffers_) munmap(b.data, b.size);
  close(sensor_);
  close(video_);
}

void Camera::Enqueue(int index) {
  v4l2_buffer buffer = {};
  buffer.index = index;
  buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  buffer.memory = V4L2_MEMORY_MMAP;
  Ioctl(video_, VIDIOC_QBUF, &buffer, "queue");
}

// Replaces the current buffer if a frame arrives in time.
bool Camera::Dequeue(int timeout_ms) {
  pollfd p = {video_, POLLIN, 0};
  if (poll(&p, 1, timeout_ms) <= 0) return false;
  v4l2_buffer buffer = {};
  buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  buffer.memory = V4L2_MEMORY_MMAP;
  Ioctl(video_, VIDIOC_DQBUF, &buffer, "dequeue");
  if (current_ >= 0) Enqueue(current_);
  current_ = buffer.index;
  sequence_ = buffer.sequence;
  return true;
}

const uint8_t* Camera::Next() {
  if (current_ >= 0) {
    Enqueue(current_);
    current_ = -1;
  }
  if (!Dequeue(2000)) Die("camera: no frame for 2 seconds");
  while (Dequeue(0)) {
  }
  return static_cast<const uint8_t*>(buffers_[current_].data);
}

void Camera::SetExposure(int lines, int gain) {
  v4l2_control control = {V4L2_CID_EXPOSURE, lines};
  Ioctl(sensor_, VIDIOC_S_CTRL, &control, "exposure");
  control = {V4L2_CID_ANALOGUE_GAIN, gain};
  Ioctl(sensor_, VIDIOC_S_CTRL, &control, "gain");
}
