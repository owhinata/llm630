// Takes pictures from the SC850SL through the hardware ISP, with Axera's SDK.
#ifndef APPS_CAMERA_DETECT_SRC_CAMERA_H_
#define APPS_CAMERA_DETECT_SRC_CAMERA_H_

#include <ax_global_type.h>
#include <ax_pool_type.h>
#include <ax_sensor_struct.h>
#include <ax_vin_api.h>

#include <functional>
#include <string>
#include <vector>

class Camera {
 public:
  static constexpr int kWidth = 3840;
  static constexpr int kHeight = 2160;

  // The memory that the camera needs; for Sdk.
  static AX_POOL_FLOORPLAN_T Pools();

  // `tuning` is a file with ISP settings; without it those in the sensor's
  // library are used.
  explicit Camera(const std::string& tuning);
  ~Camera();
  Camera(const Camera&) = delete;
  Camera& operator=(const Camera&) = delete;

  // The picture is NV12 without compression, in memory that the hardware
  // blocks can read. Returns false after `timeout_ms`.
  bool Get(AX_IMG_INFO_T* picture, int timeout_ms);
  void Release(const AX_IMG_INFO_T& picture);

 private:
  void Open(const std::string& tuning);
  void Close();

  void* library_ = nullptr;
  AX_SENSOR_REGISTER_FUNC_T* sensor_ = nullptr;
  std::vector<std::function<void()>> undo_;
};

#endif  // APPS_CAMERA_DETECT_SRC_CAMERA_H_
