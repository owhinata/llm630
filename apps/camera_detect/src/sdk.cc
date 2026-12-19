#include "sdk.h"

#include <ax_engine_api.h>
#include <ax_ivps_api.h>
#include <ax_sys_api.h>

#include <cstdio>
#include <stdexcept>

void Check(AX_S32 result, const char* what) {
  if (result == 0) return;
  char text[160];
  snprintf(text, sizeof(text), "%s failed: 0x%x", what,
           static_cast<unsigned>(result));
  throw std::runtime_error(text);
}

Sdk::Sdk(const AX_POOL_FLOORPLAN_T& pools) {
  try {
    CHECK_AX(AX_SYS_Init());
    ++open_;
    AX_POOL_Exit();  // left over from a program that did not end properly
    CHECK_AX(AX_POOL_SetConfig(&pools));
    CHECK_AX(AX_POOL_Init());
    ++open_;
    // The ISP library needs the NPU, too.
    AX_ENGINE_NPU_ATTR_T npu = {};
    npu.eHardMode = AX_ENGINE_VIRTUAL_NPU_DISABLE;
    CHECK_AX(AX_ENGINE_Init(&npu));
    ++open_;
    CHECK_AX(AX_IVPS_Init());
    ++open_;
  } catch (...) {
    Close();
    throw;
  }
}

Sdk::~Sdk() { Close(); }

void Sdk::Close() {
  if (open_ > 3) AX_IVPS_Deinit();
  if (open_ > 2) AX_ENGINE_Deinit();
  if (open_ > 1) AX_POOL_Exit();
  if (open_ > 0) AX_SYS_Deinit();
}

Buffer::Buffer(size_t size, bool cached) : size_(size) {
  const auto allocate = cached ? AX_SYS_MemAllocCached : AX_SYS_MemAlloc;
  Check(allocate(&address_, &data_, size, 4096,
                 reinterpret_cast<const AX_S8*>("camera_detect")),
        "allocating memory for the hardware");
}

Buffer::~Buffer() { AX_SYS_MemFree(address_, data_); }

void Buffer::Invalidate(size_t size) const {
  AX_SYS_MinvalidateCache(address_, data_, size);
}

AX_VIDEO_FRAME_T Nv12Frame(const Buffer& buffer, int width, int height) {
  AX_VIDEO_FRAME_T frame = {};
  frame.u32Width = width;
  frame.u32Height = height;
  frame.enImgFormat = AX_FORMAT_YUV420_SEMIPLANAR;
  frame.u32PicStride[0] = frame.u32PicStride[1] = width;
  frame.u64PhyAddr[0] = buffer.address();
  frame.u64PhyAddr[1] = buffer.address() + width * height;
  frame.u32FrameSize = width * height * 3 / 2;
  return frame;
}
