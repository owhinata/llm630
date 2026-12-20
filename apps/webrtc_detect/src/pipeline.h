// Camera, detection, drawing and H.264 encoder as one GStreamer pipeline.
#ifndef APPS_WEBRTC_DETECT_SRC_PIPELINE_H_
#define APPS_WEBRTC_DETECT_SRC_PIPELINE_H_

#include <ax_global_type.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "axbuffer.h"
#include "faces.h"
#include "yolo.h"

enum class Drawing {
  kAutomatic,  // faces if the model finds only heads, otherwise boxes
  kBoxes,
  kFaces,
};

struct PipelineOptions {
  std::string model;
  int width = 1280, height = 720;  // of the video
  int bitrate = 4000;              // kbit/s
  Drawing drawing = Drawing::kAutomatic;
  float threshold = 0;    // 0: 0.45, with faces 0.25
  int64_t pictures = -1;  // stop after so many
  bool print = false;     // the objects of each picture
};

// The pictures stay in the hardware's memory; nothing copies them:
//
//   axcamerasrc ! appsink   4K; Scale() makes the small picture
//   appsrc ! axh264enc ! h264parse ! tee   Detect() finds and draws the objects
//
// Scale() and Detect() have their own threads, so that each has the whole time
// of a picture.
class Pipeline {
 public:
  explicit Pipeline(const PipelineOptions& options);
  ~Pipeline();
  Pipeline(const Pipeline&) = delete;
  Pipeline& operator=(const Pipeline&) = delete;

  // `loop` ends after an error in a thread or in GStreamer, and after the last
  // picture.
  void Start(GMainLoop* loop);
  // Throws the error that ended the pipeline, if any. Then prints how fast it
  // was.
  void Finish();

  GstElement* pipeline() const { return pipeline_; }
  // Gets the H.264 video, for any number of viewers.
  GstElement* tee() const { return tee_; }
  // The encoder works only while there are viewers.
  void SetViewers(int count) { viewers_ = count; }

 private:
  struct Picture {
    AX_VIDEO_FRAME_T frame;
    GstClockTime time;
  };
  void Scale();
  void Detect();
  void Send(const Picture& picture, const std::vector<Detection>& found);
  void Stop(std::exception_ptr error);
  static gboolean OnMessage(GstBus* bus, GstMessage* message, gpointer self);

  const PipelineOptions options_;
  const std::shared_ptr<Sdk> sdk_;
  const std::shared_ptr<PicturePool> pool_;
  Yolo yolo_;
  std::unique_ptr<Faces> faces_;  // null: draw boxes
  float threshold_;
  GMainLoop* loop_ = nullptr;
  GstElement* pipeline_ = nullptr;
  GstElement* tee_ = nullptr;
  GstAppSink* camera_ = nullptr;
  GstAppSrc* video_ = nullptr;
  std::atomic<int> viewers_{0};
  std::atomic<bool> stop_{false};

  std::mutex mutex_;  // for the members below
  std::condition_variable changed_;
  bool waiting_ = false;  // next_ has a picture for Detect()
  Picture next_ = {};
  std::exception_ptr error_;

  // Used by one thread each, and by Finish() after their end.
  uint64_t first_ = 0, last_ = 0;
  int64_t scaled_ = 0, late_ = 0, count_ = 0;
  double start_ = 0, end_ = 0, scale_ms_ = 0, detect_ms_ = 0, draw_ms_ = 0;
  int64_t sent_ = 0;
  std::thread scale_thread_, detect_thread_;
};

#endif  // APPS_WEBRTC_DETECT_SRC_PIPELINE_H_
