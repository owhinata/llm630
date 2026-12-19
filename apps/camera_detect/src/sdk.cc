#include "sdk.h"

#include <ax_engine_api.h>
#include <ax_ivps_api.h>
#include <ax_sys_api.h>
#include <ax_venc_api.h>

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
    AX_VENC_MOD_ATTR_T encoders = {};
    encoders.enVencType = AX_VENC_MULTI_ENCODER;
    encoders.stModThdAttr.u32TotalThreadNum = 1;
    CHECK_AX(AX_VENC_Init(&encoders));
    ++open_;
  } catch (...) {
    Close();
    throw;
  }
}

Sdk::~Sdk() { Close(); }

void Sdk::Close() {
  if (open_ > 4) AX_VENC_Deinit();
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

PicturePool::PicturePool(int width, int height, int count)
    : width_(width), height_(height) {
  AX_POOL_CONFIG_T config = {};
  config.MetaSize = 4096;
  config.BlkSize = width * height * 3 / 2;
  config.BlkCnt = count;
  config.CacheMode = AX_POOL_CACHE_MODE_NONCACHE;
  snprintf(reinterpret_cast<char*>(config.PartitionName),
           sizeof(config.PartitionName), "anonymous");
  pool_ = AX_POOL_CreatePool(&config);
  if (pool_ == AX_INVALID_POOLID)
    throw std::runtime_error("no memory for pictures");
  if (const AX_S32 result = AX_POOL_MmapPool(pool_)) {
    AX_POOL_DestroyPool(pool_);
    Check(result, "AX_POOL_MmapPool");
  }
}

PicturePool::~PicturePool() {
  AX_POOL_MunmapPool(pool_);
  AX_POOL_DestroyPool(pool_);
}

AX_VIDEO_FRAME_T PicturePool::Get() const {
  const AX_BLK block =
      AX_POOL_GetBlock(pool_, width_ * height_ * 3 / 2, nullptr);
  if (block == AX_INVALID_BLOCKID)
    throw std::runtime_error("all pictures are in use");
  AX_VIDEO_FRAME_T frame = {};
  frame.u32Width = width_;
  frame.u32Height = height_;
  frame.enImgFormat = AX_FORMAT_YUV420_SEMIPLANAR;
  frame.u32PicStride[0] = frame.u32PicStride[1] = width_;
  frame.u64PhyAddr[0] = AX_POOL_Handle2PhysAddr(block);
  frame.u64PhyAddr[1] = frame.u64PhyAddr[0] + width_ * height_;
  frame.u32BlkId[0] = block;
  frame.u32FrameSize = width_ * height_ * 3 / 2;
  return frame;
}

void PicturePool::Release(const AX_VIDEO_FRAME_T& picture) const {
  AX_POOL_ReleaseBlock(picture.u32BlkId[0]);
}

uint8_t* PicturePool::Data(const AX_VIDEO_FRAME_T& picture) const {
  return static_cast<uint8_t*>(AX_POOL_GetBlockVirAddr(picture.u32BlkId[0]));
}
