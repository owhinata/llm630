#include "pipeline.h"

#include <ax_ivps_api.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <utility>
#include <vector>

#include "draw.h"
#include "sdk.h"

namespace {

// Two in the threads, and those in the encoder and before it
constexpr int kPictures = 10;
constexpr GstClockTime kTimeout = 3 * GST_SECOND;

double Milliseconds() {
  return std::chrono::duration<double, std::milli>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

AX_IVPS_CROP_RESIZE_ATTR_T Stretch() {
  AX_IVPS_CROP_RESIZE_ATTR_T a = {};
  a.tAspectRatio.eMode = AX_IVPS_ASPECT_RATIO_STRETCH;
  return a;
}

}  // namespace

Pipeline::Pipeline(const PipelineOptions& options)
    : options_(options),
      sdk_(ax::GetSdk()),
      pool_(std::make_shared<PicturePool>(options.width, options.height,
                                          kPictures)),
      yolo_(options.model, options.width, options.height) {
  const bool only_heads =
      yolo_.names().size() == 1 && yolo_.names()[0] == "head";
  const bool faces = options.drawing == Drawing::kFaces ||
                     (options.drawing == Drawing::kAutomatic && only_heads);
  threshold_ = options.threshold;
  if (!threshold_) threshold_ = faces ? 0.25f : 0.45f;
  if (faces) {
    faces_ = std::make_unique<Faces>(options.width, options.height, threshold_);
    threshold_ = std::min(threshold_, Faces::kLowest);
  }
  const std::string description =
      "axcamerasrc ! appsink name=camera sync=false async=false max-buffers=1 "
      "drop=true "
      "appsrc name=video is-live=true format=time max-buffers=2 "
      "leaky-type=downstream caps=video/x-raw,format=NV12,width=" +
      std::to_string(options.width) +
      ",height=" + std::to_string(options.height) +
      ",framerate=30/1,interlace-mode=progressive ! axh264enc gop-size=300 "
      "min-force-key-unit-interval=1000000000 bitrate=" +
      std::to_string(options.bitrate) +
      " ! h264parse ! tee name=tee allow-not-linked=true";
  GError* error = nullptr;
  pipeline_ = gst_parse_launch(description.c_str(), &error);
  if (error) {
    const std::string text = error->message;
    g_error_free(error);
    if (pipeline_) gst_object_unref(pipeline_);
    throw std::runtime_error(text);
  }
  tee_ = gst_bin_get_by_name(GST_BIN(pipeline_), "tee");
  camera_ = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline_), "camera"));
  video_ = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(pipeline_), "video"));
}

Pipeline::~Pipeline() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  changed_.notify_all();
  // Also ends the waiting for a picture.
  gst_element_set_state(pipeline_, GST_STATE_NULL);
  if (scale_thread_.joinable()) scale_thread_.join();
  if (detect_thread_.joinable()) detect_thread_.join();
  if (waiting_) pool_->Release(next_.frame);
  GstBus* bus = gst_element_get_bus(pipeline_);
  gst_bus_remove_watch(bus);
  gst_object_unref(bus);
  gst_object_unref(video_);
  gst_object_unref(camera_);
  gst_object_unref(tee_);
  gst_object_unref(pipeline_);
}

void Pipeline::Start(GMainLoop* loop) {
  loop_ = loop;
  GstBus* bus = gst_element_get_bus(pipeline_);
  gst_bus_add_watch(bus, OnMessage, this);
  gst_object_unref(bus);
  // If this fails, the bus has the reason.
  gst_element_set_state(pipeline_, GST_STATE_PLAYING);
  scale_thread_ = std::thread(&Pipeline::Scale, this);
  detect_thread_ = std::thread(&Pipeline::Detect, this);
}

gboolean Pipeline::OnMessage(GstBus*, GstMessage* message, gpointer self) {
  auto* p = static_cast<Pipeline*>(self);
  if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) {
    GError* error = nullptr;
    gchar* details = nullptr;
    gst_message_parse_error(message, &error, &details);
    const std::string text = std::string(GST_OBJECT_NAME(message->src)) + ": " +
                             error->message + " (" + (details ? details : "") +
                             ")";
    g_error_free(error);
    g_free(details);
    p->Stop(std::make_exception_ptr(std::runtime_error(text)));
  } else if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_LATENCY) {
    gst_bin_recalculate_latency(GST_BIN(p->pipeline_));
  }
  return G_SOURCE_CONTINUE;
}

void Pipeline::Stop(std::exception_ptr error) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    stop_ = true;
    error_ = error;
  }
  changed_.notify_all();
  g_main_loop_quit(loop_);
}

void Pipeline::Scale() try {
  const AX_IVPS_CROP_RESIZE_ATTR_T stretch = Stretch();
  while (!stop_) {
    GstSample* sample = gst_app_sink_try_pull_sample(camera_, kTimeout);
    if (!sample) {
      if (stop_) return;
      throw std::runtime_error("the camera sends no pictures");
    }
    const std::unique_ptr<GstSample, decltype(&gst_sample_unref)> owner(
        sample, gst_sample_unref);
    GstBuffer* buffer = gst_sample_get_buffer(sample);
    const AX_VIDEO_FRAME_T* from = ax::GetPicture(buffer);
    if (!from) throw std::runtime_error("the camera's pictures are no Axera's");
    const double start = Milliseconds();
    last_ = from->u64SeqNum;
    if (!scaled_) {
      first_ = last_;
      start_ = start;
    }
    Picture picture = {pool_->Get(), GST_BUFFER_PTS(buffer)};
    const AX_S32 result = AX_IVPS_CropResizeVpp(from, &picture.frame, &stretch);
    if (result) {
      pool_->Release(picture.frame);
      Check(result, "AX_IVPS_CropResizeVpp");
    }
    end_ = Milliseconds();
    scale_ms_ += end_ - start;
    ++scaled_;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      // Rather the newest picture than every one
      if (waiting_) {
        pool_->Release(next_.frame);
        ++late_;
      }
      next_ = picture;
      waiting_ = true;
    }
    changed_.notify_all();
  }
} catch (...) {
  Stop(std::current_exception());
}

void Pipeline::Detect() try {
  const AX_IVPS_CROP_RESIZE_ATTR_T stretch = Stretch();
  AX_VIDEO_FRAME_T input = yolo_.input();
  while (count_ != options_.pictures) {
    Picture picture;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      changed_.wait(lock, [this] { return waiting_ || stop_; });
      if (stop_) return;
      picture = next_;
      waiting_ = false;
    }
    const double start = Milliseconds();
    const AX_S32 result =
        AX_IVPS_CropResizeTdp(&picture.frame, &input, &stretch);
    if (result) {
      pool_->Release(picture.frame);
      Check(result, "AX_IVPS_CropResizeTdp");
    }
    const std::vector<Detection> found = yolo_.Detect(threshold_);
    if (faces_) faces_->Update(found);
    const double detected = Milliseconds();
    detect_ms_ += detected - start;
    ++count_;
    if (options_.print) {
      for (const Detection& d : found)
        printf("%s %.2f [%.3f %.3f %.3f %.3f]  ", d.name, d.score, d.left,
               d.top, d.right, d.bottom);
      printf("\n");
      fflush(stdout);
    }
    if (viewers_ > 0) {
      Send(picture, found);
      draw_ms_ += Milliseconds() - detected;
      ++sent_;
    } else {
      pool_->Release(picture.frame);
    }
  }
  Stop(nullptr);
} catch (...) {
  Stop(std::current_exception());
}

void Pipeline::Send(const Picture& picture,
                    const std::vector<Detection>& found) {
  GstBuffer* buffer =
      ax::Wrap(picture.frame, sdk_,
               [pool = pool_, frame = picture.frame] { pool->Release(frame); });
  GST_BUFFER_PTS(buffer) = picture.time;
  if (faces_ || !found.empty()) {
    GstMapInfo map;
    GstMemory* memory = gst_buffer_peek_memory(buffer, 0);
    if (!gst_memory_map(memory, &map, GST_MAP_READWRITE)) {
      gst_buffer_unref(buffer);
      throw std::runtime_error("cannot draw into the picture");
    }
    if (faces_)
      faces_->Draw(map.data);
    else
      Draw(found, options_.width, options_.height, map.data);
    gst_memory_unmap(memory, &map);
  }
  gst_app_src_push_buffer(video_, buffer);  // takes the buffer
}

void Pipeline::Finish() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  changed_.notify_all();
  if (scale_thread_.joinable()) scale_thread_.join();
  if (detect_thread_.joinable()) detect_thread_.join();
  if (count_ > 0 && scaled_ > 1) {
    fprintf(stderr,
            "%lld pictures, %.1f per second, %lld skipped; scaling %.1f ms, "
            "detection %.1f ms",
            static_cast<long long>(count_),  // NOLINT(runtime/int)
            (scaled_ - 1) * 1e3 / (end_ - start_),
            static_cast<long long>(last_ - first_ + 1 - scaled_ +  // NOLINT
                                   late_),
            scale_ms_ / scaled_, detect_ms_ / count_);
    if (sent_) fprintf(stderr, ", drawing %.1f ms", draw_ms_ / sent_);
    fprintf(stderr, "\n");
  }
  if (error_) std::rethrow_exception(error_);
}
