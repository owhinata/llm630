#include "jpeg.h"

#include <ax_venc_api.h>

namespace {
constexpr int kQuality = 80;
}  // namespace

JpegEncoder::JpegEncoder(int max_width, int max_height)
    : output_(max_width * max_height * 3 / 2, true) {
  AX_VENC_MOD_ATTR_T module = {};
  module.enVencType = AX_VENC_JPEG_ENCODER;
  module.stModThdAttr.u32TotalThreadNum = 1;
  CHECK_AX(AX_VENC_Init(&module));
}

JpegEncoder::~JpegEncoder() { AX_VENC_Deinit(); }

std::vector<uint8_t> JpegEncoder::Encode(const AX_VIDEO_FRAME_T& picture) {
  AX_JPEG_ENCODE_ONCE_PARAMS_T job = {};
  job.u32Width = picture.u32Width;
  job.u32Height = picture.u32Height;
  job.enImgFormat = picture.enImgFormat;
  for (int i = 0; i < 3; ++i) {
    job.u32PicStride[i] = picture.u32PicStride[i];
    job.u64PhyAddr[i] = picture.u64PhyAddr[i];
  }
  job.u32OutBufSize = output_.size();
  job.ulPhyAddr = output_.address();
  job.pu8Addr = output_.data();
  job.enStrmBufType = AX_STREAM_BUF_CACHE;
  job.stJpegParam.u32Qfactor = kQuality;
  CHECK_AX(AX_VENC_JpegEncodeOneFrame(&job));
  output_.Invalidate(job.u32Len);
  return std::vector<uint8_t>(output_.data(), output_.data() + job.u32Len);
}
