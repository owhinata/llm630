#include "camera.h"

#include <ax_buffer_tool.h>
#include <ax_isp_3a_api.h>
#include <ax_isp_api.h>
#include <ax_mipi_rx_api.h>
#include <dlfcn.h>

#include <cstdio>
#include <memory>
#include <stdexcept>

#include "sdk.h"

namespace {

constexpr AX_U8 kPipe = 0;
constexpr AX_U8 kDev = 0;
constexpr AX_U32 kReceiver = 0;
constexpr AX_U8 kClock = 0;
constexpr AX_S8 kI2cBus = 0;

// Pictures between two looks at the exposure
constexpr int kCheckEvery = 15;
// Allow a short exposure when the picture is brighter than it should be by this
// factor, and forbid it again when the exposure is longer than this, in
// microseconds. With 10 ms, the factor stands for 4 ms.
constexpr float kTooBright = 2.5f;
constexpr AX_U32 kLongEnough = 6000;

AX_POOL_CONFIG_T Pool(AX_IMG_FORMAT_E format, AX_COMPRESS_MODE_E mode,
                      AX_U32 level, AX_U32 count) {
  AX_FRAME_COMPRESS_INFO_T compress = {};
  compress.enCompressMode = mode;
  compress.u32CompressLevel = level;
  AX_POOL_CONFIG_T pool = {};
  pool.MetaSize = 4096;
  pool.CacheMode = AX_POOL_CACHE_MODE_NONCACHE;
  pool.BlkSize = AX_VIN_GetImgBufferSize(Camera::kHeight, Camera::kWidth,
                                         format, &compress, 0);
  pool.BlkCnt = count;
  snprintf(reinterpret_cast<char*>(pool.PartitionName),
           sizeof(pool.PartitionName), "anonymous");
  return pool;
}

}  // namespace

AX_POOL_FLOORPLAN_T Camera::Pools() {
  AX_POOL_FLOORPLAN_T pools = {};
  pools.CommPool[0] =
      Pool(AX_FORMAT_YUV420_SEMIPLANAR, AX_COMPRESS_MODE_NONE, 0, 6);
  return pools;
}

Camera::Camera(const std::string& tuning, int mains_hz) : mains_hz_(mains_hz) {
  try {
    Open(tuning);
  } catch (...) {
    Close();
    throw;
  }
}

Camera::~Camera() { Close(); }

void Camera::Close() {
  while (!undo_.empty()) {
    undo_.back()();
    undo_.pop_back();
  }
}

void Camera::Open(const std::string& tuning) {
  // The sensor's library uses libax_sys without naming it. In a plugin, the
  // functions are not visible to others until the library is opened like this.
  dlopen("libax_sys.so", RTLD_NOW | RTLD_GLOBAL | RTLD_NOLOAD);
  library_ = dlopen("libsns_sc850sl.so", RTLD_NOW);
  if (library_ == nullptr) throw std::runtime_error(dlerror());
  undo_.push_back([this] { dlclose(library_); });
  sensor_ = static_cast<AX_SENSOR_REGISTER_FUNC_T*>(
      dlsym(library_, "gSnssc850slObj"));
  if (sensor_ == nullptr) throw std::runtime_error(dlerror());

  CHECK_AX(AX_VIN_Init());
  undo_.push_back([] { AX_VIN_Deinit(); });
  CHECK_AX(AX_MIPI_RX_Init());
  undo_.push_back([] { AX_MIPI_RX_DeInit(); });
  AX_POOL_FLOORPLAN_T private_pools = {};
  private_pools.CommPool[0] =
      Pool(AX_FORMAT_BAYER_RAW_10BPP_PACKED, AX_COMPRESS_MODE_LOSSY, 0, 6);
  CHECK_AX(AX_VIN_SetPoolAttr(&private_pools));

  // The values below are those of sc850sl_sdr_4lane.ini in the SDK. The board
  // has no reset line to the sensor, so pfn_sensor_reset is not called.
  CHECK_AX(AX_ISP_OpenSnsClk(kClock, AX_SNS_CLK_24M));
  undo_.push_back([] { AX_ISP_CloseSnsClk(kClock); });

  AX_MIPI_RX_DEV_T mipi = {};
  mipi.eInputMode = AX_INPUT_MODE_MIPI;
  mipi.tMipiAttr.ePhyMode = AX_MIPI_PHY_TYPE_DPHY;
  mipi.tMipiAttr.eLaneNum = AX_MIPI_DATA_LANE_4;
  mipi.tMipiAttr.nDataRate = 1080;
  mipi.tMipiAttr.nDataLaneMap[0] = 0;
  mipi.tMipiAttr.nDataLaneMap[1] = 1;
  mipi.tMipiAttr.nDataLaneMap[2] = 3;
  mipi.tMipiAttr.nDataLaneMap[3] = 4;
  mipi.tMipiAttr.nClkLane[0] = 2;
  mipi.tMipiAttr.nClkLane[1] = 5;
  CHECK_AX(AX_MIPI_RX_SetLaneCombo(AX_LANE_COMBO_MODE_0));
  CHECK_AX(AX_MIPI_RX_SetAttr(kReceiver, &mipi));
  CHECK_AX(AX_MIPI_RX_Reset(kReceiver));
  CHECK_AX(AX_MIPI_RX_Start(kReceiver));
  undo_.push_back([] { AX_MIPI_RX_Stop(kReceiver); });

  AX_VIN_DEV_ATTR_T dev = {};
  dev.bImgDataEnable = AX_TRUE;
  dev.eDevMode = AX_VIN_DEV_ONLINE;
  dev.eSnsIntfType = AX_SNS_INTF_TYPE_MIPI_RAW;
  for (auto& region : dev.tDevImgRgn) region = {0, 0, kWidth, kHeight};
  dev.ePixelFmt = AX_FORMAT_BAYER_RAW_10BPP_PACKED;
  dev.eBayerPattern = AX_BP_RGGB;
  dev.eSnsMode = AX_SNS_LINEAR_MODE;
  dev.eSnsOutputMode = AX_SNS_NORMAL;
  dev.tFrameRateCtrl = {AX_INVALID_FRMRATE, AX_INVALID_FRMRATE};
  CHECK_AX(AX_VIN_CreateDev(kDev, &dev));
  undo_.push_back([] { AX_VIN_DestroyDev(kDev); });
  CHECK_AX(AX_VIN_SetDevAttr(kDev, &dev));
  AX_VIN_DEV_BIND_PIPE_T bind = {};
  bind.nNum = 1;
  bind.nPipeId[0] = kPipe;
  bind.nHDRSel[0] = 1;
  CHECK_AX(AX_VIN_SetDevBindPipe(kDev, &bind));
  CHECK_AX(AX_VIN_SetDevBindMipi(kDev, kReceiver));

  AX_VIN_PIPE_ATTR_T pipe = {};
  pipe.ePipeWorkMode = AX_VIN_PIPE_NORMAL_MODE1;
  pipe.tPipeImgRgn = {0, 0, kWidth, kHeight};
  pipe.nWidthStride = kWidth;
  pipe.eBayerPattern = AX_BP_RGGB;
  pipe.ePixelFmt = AX_FORMAT_BAYER_RAW_10BPP_PACKED;
  pipe.eSnsMode = AX_SNS_LINEAR_MODE;
  pipe.tCompressInfo = {AX_COMPRESS_MODE_LOSSY, 0};
  pipe.tNrAttr.t3DnrAttr.tCompressInfo = {AX_COMPRESS_MODE_LOSSLESS, 0};
  pipe.tFrameRateCtrl = {AX_INVALID_FRMRATE, AX_INVALID_FRMRATE};
  CHECK_AX(AX_VIN_CreatePipe(kPipe, &pipe));
  undo_.push_back([] { AX_VIN_DestroyPipe(kPipe); });
  CHECK_AX(AX_VIN_SetPipeAttr(kPipe, &pipe));
  CHECK_AX(AX_VIN_SetPipeFrameSource(kPipe, AX_VIN_FRAME_SOURCE_ID_IFE,
                                     AX_VIN_FRAME_SOURCE_TYPE_DEV));

  CHECK_AX(AX_ISP_RegisterSensor(kPipe, sensor_));
  undo_.push_back([] { AX_ISP_UnRegisterSensor(kPipe); });
  AX_SNS_COMMBUS_T bus = {};
  bus.I2cDev = kI2cBus;
  bus.busType = ISP_SNS_CONNECT_I2C_TYPE;
  CHECK_AX(sensor_->pfn_sensor_set_bus_info(kPipe, bus));
  AX_SNS_ATTR_T sensor = {};
  sensor.nWidth = kWidth;
  sensor.nHeight = kHeight;
  sensor.fFrameRate = 30;
  sensor.eSnsMode = AX_SNS_LINEAR_MODE;
  sensor.eRawType = AX_RT_RAW10;
  sensor.eBayerPattern = AX_BP_RGGB;
  CHECK_AX(AX_ISP_SetSnsAttr(kPipe, &sensor));

  CHECK_AX(AX_ISP_Create(kPipe));
  undo_.push_back([] { AX_ISP_Destroy(kPipe); });
  CHECK_AX(AX_ISP_ALG_AeRegisterSensor(kPipe, sensor_));
  undo_.push_back([] { AX_ISP_ALG_AeUnRegisterSensor(kPipe); });
  AX_ISP_AE_REGFUNCS_T ae = {};
  ae.pfnAe_Init = AX_ISP_ALG_AeInit;
  ae.pfnAe_Exit = AX_ISP_ALG_AeDeInit;
  ae.pfnAe_Run = AX_ISP_ALG_AeRun;
  ae.pfnAe_Ctrl = AX_ISP_ALG_AeCtrl;
  CHECK_AX(AX_ISP_RegisterAeLibCallback(kPipe, &ae));
  undo_.push_back([] { AX_ISP_UnRegisterAeLibCallback(kPipe); });
  CHECK_AX(AX_ISP_ALG_AwbRegisterSensor(kPipe, sensor_));
  undo_.push_back([] { AX_ISP_ALG_AwbUnRegisterSensor(kPipe); });
  AX_ISP_AWB_REGFUNCS_T awb = {};
  awb.pfnAwb_Init = AX_ISP_ALG_AwbInit;
  awb.pfnAwb_Exit = AX_ISP_ALG_AwbDeInit;
  awb.pfnAwb_Run = AX_ISP_ALG_AwbRun;
  awb.pfnAwb_Ctrl = AX_ISP_ALG_AwbCtrl;
  CHECK_AX(AX_ISP_RegisterAwbLibCallback(kPipe, &awb));
  undo_.push_back([] { AX_ISP_UnRegisterAwbLibCallback(kPipe); });
  if (!tuning.empty()) CHECK_AX(AX_ISP_LoadBinParams(kPipe, tuning.c_str()));
  CHECK_AX(AX_ISP_Open(kPipe));
  undo_.push_back([] { AX_ISP_Close(kPipe); });

  AX_VIN_CHN_ATTR_T channel = {};
  channel.nWidth = kWidth;
  channel.nHeight = kHeight;
  channel.nWidthStride = kWidth;
  channel.eImgFormat = AX_FORMAT_YUV420_SEMIPLANAR;
  channel.nDepth = 2;
  channel.tFrameRateCtrl = {AX_INVALID_FRMRATE, AX_INVALID_FRMRATE};
  CHECK_AX(AX_VIN_SetChnAttr(kPipe, AX_VIN_CHN_ID_MAIN, &channel));
  CHECK_AX(AX_VIN_EnableChn(kPipe, AX_VIN_CHN_ID_MAIN));
  undo_.push_back([] { AX_VIN_DisableChn(kPipe, AX_VIN_CHN_ID_MAIN); });
  CHECK_AX(AX_VIN_StartPipe(kPipe));
  undo_.push_back([] { AX_VIN_StopPipe(kPipe); });
  CHECK_AX(AX_ISP_Start(kPipe));
  undo_.push_back([] { AX_ISP_Stop(kPipe); });
  CHECK_AX(AX_VIN_EnableDev(kDev));
  undo_.push_back([] { AX_VIN_DisableDev(kDev); });
  if (mains_hz_) CHECK_AX(SetAntiFlicker(true));
  CHECK_AX(AX_ISP_StreamOn(kPipe));
  undo_.push_back([] { AX_ISP_StreamOff(kPipe); });
}

bool Camera::Get(AX_IMG_INFO_T* picture, int timeout_ms) {
  if (AX_VIN_GetYuvFrame(kPipe, AX_VIN_CHN_ID_MAIN, picture, timeout_ms))
    return false;
  if (mains_hz_ && ++pictures_ % kCheckEvery == 0) CheckExposure();
  return true;
}

AX_S32 Camera::SetAntiFlicker(bool always) {
  // Large, so not on the stack
  const auto settings = std::make_unique<AX_ISP_IQ_AE_PARAM_T>();
  AX_S32 result = AX_ISP_IQ_GetAeParam(kPipe, settings.get());
  if (result) return result;
  AX_ISP_IQ_AE_ANTIFLICKER_PARAMS_T& flicker =
      settings->tAeAlgAuto.tAntiFlickerParam;
  // Keep the exposure at a multiple of the period and fill the gap with gain.
  // The default strategy does this only for the shortest exposure.
  settings->tAeAlgAuto.nStrategyMode = 0;
  flicker.nAntiFlickerMode = 1;  // with the period below
  flicker.nFlickerPeriod = mains_hz_ == 60;
  flicker.nOverExpMode = !always;
  flicker.nUnderExpMode = 0;
  result = AX_ISP_IQ_SetAeParam(kPipe, settings.get());
  if (!result) always_ = always;
  return result;
}

// The shortest exposure without stripes is 10 ms (8.3 ms with 60 Hz). In bright
// light, stripes are better than a white picture.
void Camera::CheckExposure() {
  AX_ISP_IQ_AE_STATUS_T status = {};
  if (AX_ISP_IQ_GetAeStatus(kPipe, &status)) return;
  const float target = status.tExpStatus.nSetPoint;
  const float brightness = status.tAlgStatus.nMeanLuma;
  if (always_ && brightness > kTooBright * target)
    SetAntiFlicker(false);
  else if (!always_ && status.tExpStatus.nShutter > kLongEnough)
    SetAntiFlicker(true);
}

void Camera::Release(const AX_IMG_INFO_T& picture) {
  AX_VIN_ReleaseYuvFrame(kPipe, AX_VIN_CHN_ID_MAIN, &picture);
}
