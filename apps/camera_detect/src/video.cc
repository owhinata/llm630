#include "video.h"

#include <ax_venc_api.h>

#include <utility>

#include "sdk.h"

namespace {
constexpr VENC_CHN kChannel = 0;
constexpr int kKilobits = 4000;  // per second
constexpr int kFrameRate = 30;
}  // namespace

VideoEncoder::VideoEncoder(int width, int height, Receiver receiver)
    : receiver_(std::move(receiver)) {
  AX_VENC_CHN_ATTR_T a = {};
  a.stVencAttr.enType = PT_H264;
  a.stVencAttr.u32MaxPicWidth = a.stVencAttr.u32PicWidthSrc = width;
  a.stVencAttr.u32MaxPicHeight = a.stVencAttr.u32PicHeightSrc = height;
  a.stVencAttr.enProfile = AX_VENC_H264_HIGH_PROFILE;
  a.stVencAttr.enLevel = AX_VENC_H264_LEVEL_4;
  a.stVencAttr.enLinkMode = AX_UNLINK_MODE;
  a.stVencAttr.enMemSource = AX_MEMORY_SOURCE_CMM;
  a.stVencAttr.u32BufSize = width * height * 3 / 2;
  a.stVencAttr.u8InFifoDepth = kMaxWaiting;
  a.stVencAttr.u8OutFifoDepth = kMaxWaiting;
  a.stRcAttr.enRcMode = AX_VENC_RC_MODE_H264CBR;
  a.stRcAttr.s32FirstFrameStartQp = -1;
  a.stRcAttr.stFrameRate.fSrcFrameRate = kFrameRate;
  a.stRcAttr.stFrameRate.fDstFrameRate = kFrameRate;
  AX_VENC_H264_CBR_T& rate = a.stRcAttr.stH264Cbr;
  rate.u32Gop = 2 * kFrameRate;
  rate.u32StatTime = 1;
  rate.u32BitRate = kKilobits;
  rate.u32MaxQp = rate.u32MaxIQp = 51;
  rate.u32MinQp = rate.u32MinIQp = 10;
  rate.u32MaxIprop = 40;
  rate.u32MinIprop = 10;
  rate.s32IntraQpDelta = -2;
  rate.s32DeBreathQpDelta = -2;
  rate.u32IdrQpDeltaRange = 10;
  a.stGopAttr.enGopMode = AX_VENC_GOPMODE_NORMALP;
  CHECK_AX(AX_VENC_CreateChn(kChannel, &a));
  try {
    // Tells the browser that pictures come in order, so that it does not wait
    // for later ones.
    AX_VENC_VUI_PARAM_T vui = {};
    CHECK_AX(AX_VENC_GetVuiParam(kChannel, &vui));
    vui.stVuiBitstreamRestric.bitstream_restriction_flag = 1;
    CHECK_AX(AX_VENC_SetVuiParam(kChannel, &vui));
    AX_VENC_RECV_PIC_PARAM_T start = {};
    start.s32RecvPicNum = -1;
    CHECK_AX(AX_VENC_StartRecvFrame(kChannel, &start));
  } catch (...) {
    AX_VENC_DestroyChn(kChannel);
    throw;
  }
  thread_ = std::thread(&VideoEncoder::Receive, this);
}

VideoEncoder::~VideoEncoder() {
  stop_ = true;
  thread_.join();
  AX_VENC_StopRecvFrame(kChannel);
  AX_VENC_DestroyChn(kChannel);
}

void VideoEncoder::Send(const AX_VIDEO_FRAME_T& picture,
                        const std::vector<Detection>& found) {
  Check(error_, "AX_VENC_GetStream");
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (waiting_.size() >= kMaxWaiting) return;
    waiting_.emplace_back(picture.u64PTS, found);
  }
  AX_VIDEO_FRAME_INFO_T frame = {};
  frame.stVFrame = picture;
  CHECK_AX(AX_VENC_SendFrame(kChannel, &frame, 1000));
}

void VideoEncoder::RequestKey() {
  CHECK_AX(AX_VENC_RequestIDR(kChannel, AX_TRUE));
}

void VideoEncoder::Receive() {
  while (!stop_) {
    AX_VENC_STREAM_T stream = {};
    const AX_S32 result = AX_VENC_GetStream(kChannel, &stream, 200);
    if (result == AX_ERR_VENC_QUEUE_EMPTY || result == AX_ERR_VENC_BUF_EMPTY ||
        result == AX_ERR_VENC_TIMEOUT)
      continue;
    if (result) {
      error_ = result;
      return;
    }
    const AX_VENC_PACK_T& pack = stream.stPack;
    std::vector<Detection> found;
    {
      // The encoder may lose a picture without an error.
      std::lock_guard<std::mutex> lock(mutex_);
      while (!waiting_.empty() && waiting_.front().first < pack.u64PTS)
        waiting_.pop_front();
      if (!waiting_.empty() && waiting_.front().first == pack.u64PTS) {
        found = std::move(waiting_.front().second);
        waiting_.pop_front();
      }
    }
    receiver_(pack.pu8Addr, pack.u32Len, pack.u64PTS, found);
    AX_VENC_ReleaseStream(kChannel, &stream);
  }
}
