// What all parts need from Axera's SDK.
#ifndef APPS_CAMERA_DETECT_SRC_SDK_H_
#define APPS_CAMERA_DETECT_SRC_SDK_H_

#include <ax_global_type.h>
#include <ax_pool_type.h>

#include <cstddef>
#include <cstdint>

// Throws an exception that names the failed call.
void Check(AX_S32 result, const char* what);
#define CHECK_AX(call) Check(call, #call)

// The SDK itself, its memory for pictures and the NPU. Must exist as long as
// any other object of this program that uses the SDK.
class Sdk {
 public:
  explicit Sdk(const AX_POOL_FLOORPLAN_T& pools);
  ~Sdk();
  Sdk(const Sdk&) = delete;
  Sdk& operator=(const Sdk&) = delete;

 private:
  void Close();
  int open_ = 0;
};

// Memory that the hardware blocks can use.
class Buffer {
 public:
  // With `cached`, call Invalidate before the CPU reads what the hardware
  // wrote. The CPU must not write to it then.
  Buffer(size_t size, bool cached);
  ~Buffer();
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;

  uint8_t* data() const { return static_cast<uint8_t*>(data_); }
  AX_U64 address() const { return address_; }
  size_t size() const { return size_; }
  void Invalidate(size_t size) const;

 private:
  AX_U64 address_ = 0;
  void* data_ = nullptr;
  size_t size_;
};

// Describes an NV12 picture without gaps.
AX_VIDEO_FRAME_T Nv12Frame(const Buffer& buffer, int width, int height);

#endif  // APPS_CAMERA_DETECT_SRC_SDK_H_
