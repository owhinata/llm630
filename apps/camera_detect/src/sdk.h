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

// The SDK itself, its memory for pictures, the NPU and the encoders. Must exist
// as long as any other object of this program that uses the SDK.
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

// Memory for NV12 pictures without gaps that several hardware blocks use in
// turn. The video encoder accepts only such pictures.
class PicturePool {
 public:
  PicturePool(int width, int height, int count);
  ~PicturePool();
  PicturePool(const PicturePool&) = delete;
  PicturePool& operator=(const PicturePool&) = delete;

  // Throws an exception if all are in use.
  AX_VIDEO_FRAME_T Get() const;
  // The memory is free again when the hardware has finished with it, too.
  void Release(const AX_VIDEO_FRAME_T& picture) const;
  uint8_t* Data(const AX_VIDEO_FRAME_T& picture) const;

 private:
  const int width_, height_;
  AX_POOL pool_;
};

#endif  // APPS_CAMERA_DETECT_SRC_SDK_H_
