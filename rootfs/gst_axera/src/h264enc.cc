#include "h264enc.h"

#include <ax_venc_api.h>
#include <gst/video/gstvideoencoder.h>
#include <gst/video/video.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#include "axbuffer.h"

GST_DEBUG_CATEGORY_STATIC(debug);
#define GST_CAT_DEFAULT debug

namespace {

// Pictures in the encoder at once
constexpr int kMaxWaiting = 4;
constexpr guint kDefaultBitrate = 8000;
constexpr guint kDefaultGopSize = 60;

struct Level {
  int macroblocks;  // in a picture
  int per_second;
  AX_VENC_LEVEL_E value;
  const char* name;
};
// The lowest that fits is used (table A-1 of the H.264 specification).
constexpr Level kLevels[] = {
    {1620, 40500, AX_VENC_H264_LEVEL_3, "3"},
    {3600, 108000, AX_VENC_H264_LEVEL_3_1, "3.1"},
    {8192, 245760, AX_VENC_H264_LEVEL_4, "4"},
    {8704, 522240, AX_VENC_H264_LEVEL_4_2, "4.2"},
    {22080, 589824, AX_VENC_H264_LEVEL_5, "5"},
    {36864, 983040, AX_VENC_H264_LEVEL_5_1, "5.1"},
    {36864, 2073600, AX_VENC_H264_LEVEL_5_2, "5.2"},
};

const Level& FindLevel(int width, int height, double rate) {
  const int blocks = ((width + 15) / 16) * ((height + 15) / 16);
  for (const Level& l : kLevels)
    if (blocks <= l.macroblocks && blocks * rate <= l.per_second) return l;
  return kLevels[G_N_ELEMENTS(kLevels) - 1];
}

// One channel of the encoder, with a number that no other one has.
class Channel {
 public:
  Channel(AX_VENC_CHN_ATTR_T* attributes, const GstVideoInfo& info)
      : sdk_(ax::GetSdk()), copies_(info.width, info.height, kMaxWaiting + 2) {
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    AX_S32 result = AX_ERR_VENC_EXIST;
    for (id_ = 0; id_ < AX_MAX_VENC_CHN_NUM; ++id_) {
      result = AX_VENC_CreateChn(id_, attributes);
      if (result != AX_ERR_VENC_EXIST) break;
    }
    Check(result, "AX_VENC_CreateChn");
    AX_VENC_RECV_PIC_PARAM_T start = {};
    start.s32RecvPicNum = -1;
    if (const AX_S32 error = AX_VENC_StartRecvFrame(id_, &start)) {
      AX_VENC_DestroyChn(id_);
      Check(error, "AX_VENC_StartRecvFrame");
    }
  }
  ~Channel() {
    AX_VENC_StopRecvFrame(id_);
    AX_VENC_DestroyChn(id_);
  }
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;

  VENC_CHN id() const { return id_; }
  // For pictures that are not in Axera's memory
  const PicturePool& copies() const { return copies_; }

 private:
  const std::shared_ptr<Sdk> sdk_;
  const PicturePool copies_;
  VENC_CHN id_;
};

struct Waiting {
  AX_U64 time;
  guint32 frame;  // GStreamer's number of it
};

struct State {
  guint bitrate = kDefaultBitrate;
  guint gop_size = kDefaultGopSize;

  GstVideoInfo info;
  std::unique_ptr<Channel> channel;
  AX_U64 time = 0;
  AX_U64 step = 0;  // microseconds

  std::mutex mutex;  // for the members below; taken after the stream lock
  std::condition_variable changed;
  std::deque<Waiting> waiting;
  GstFlowReturn flow = GST_FLOW_OK;

  std::atomic<bool> stop{false};
  std::thread thread;
};

GstStaticPadTemplate sink_template = GST_STATIC_PAD_TEMPLATE(
    "sink", GST_PAD_SINK, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw, format=NV12, width=[136, 3840, 2], "
                    "height=[136, 2160, 2], framerate=[1/1, 120/1], "
                    "interlace-mode=progressive"));
GstStaticPadTemplate source_template = GST_STATIC_PAD_TEMPLATE(
    "src", GST_PAD_SRC, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-h264, stream-format=byte-stream, alignment=au, "
                    "profile=high"));

enum { kPropBitrate = 1, kPropGopSize };

}  // namespace

struct AxH264Enc {
  GstVideoEncoder base;
  State* state;
};
struct AxH264EncClass {
  GstVideoEncoderClass base;
};
G_DEFINE_TYPE_WITH_CODE(AxH264Enc, ax_h264_enc, GST_TYPE_VIDEO_ENCODER,
                        GST_DEBUG_CATEGORY_INIT(debug, "axh264enc", 0,
                                                "axh264enc"))

namespace {

State& GetState(gpointer object) {
  return *reinterpret_cast<AxH264Enc*>(object)->state;
}

// Gives one finished picture to GStreamer.
GstFlowReturn Deliver(GstVideoEncoder* base, guint32 number,
                      const AX_VENC_PACK_T& pack) {
  GstVideoCodecFrame* frame = gst_video_encoder_get_frame(base, number);
  if (frame == nullptr) return GST_FLOW_OK;
  const GstFlowReturn result =
      gst_video_encoder_allocate_output_frame(base, frame, pack.u32Len);
  if (result != GST_FLOW_OK) {
    gst_video_codec_frame_unref(frame);
    return result;
  }
  gst_buffer_fill(frame->output_buffer, 0, pack.pu8Addr, pack.u32Len);
  if (pack.enCodingType == AX_VENC_INTRA_FRAME)
    GST_VIDEO_CODEC_FRAME_SET_SYNC_POINT(frame);
  return gst_video_encoder_finish_frame(base, frame);
}

// Runs in its own thread, because the encoder works on several pictures at
// once.
void Receive(GstVideoEncoder* base) {
  State& s = GetState(base);
  const VENC_CHN channel = s.channel->id();
  while (!s.stop) {
    AX_VENC_STREAM_T stream = {};
    const AX_S32 result = AX_VENC_GetStream(channel, &stream, 100);
    if (result == AX_ERR_VENC_QUEUE_EMPTY || result == AX_ERR_VENC_BUF_EMPTY ||
        result == AX_ERR_VENC_TIMEOUT)
      continue;
    if (result) {
      GST_ELEMENT_ERROR(base, STREAM, ENCODE, ("The encoder failed"),
                        ("AX_VENC_GetStream: 0x%x", result));
      std::lock_guard<std::mutex> lock(s.mutex);
      s.flow = GST_FLOW_ERROR;
      s.changed.notify_all();
      return;
    }
    GST_VIDEO_ENCODER_STREAM_LOCK(base);
    for (;;) {
      Waiting w;
      {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.waiting.empty() || s.waiting.front().time > stream.stPack.u64PTS)
          break;
        w = s.waiting.front();
      }
      GstFlowReturn flow = GST_FLOW_OK;
      if (w.time == stream.stPack.u64PTS) {
        flow = Deliver(base, w.frame, stream.stPack);
      } else if (GstVideoCodecFrame* lost =
                     gst_video_encoder_get_frame(base, w.frame)) {
        GST_WARNING_OBJECT(base, "the encoder lost a picture");
        gst_video_encoder_finish_frame(base, lost);
      }
      // Only now, so that Drain() returns after the last picture.
      std::lock_guard<std::mutex> lock(s.mutex);
      s.waiting.pop_front();
      if (flow != GST_FLOW_OK) s.flow = flow;
      s.changed.notify_all();
    }
    GST_VIDEO_ENCODER_STREAM_UNLOCK(base);
    AX_VENC_ReleaseStream(channel, &stream);
  }
}

// Called with the stream lock, which Receive() needs to make room. Returns when
// at most `count` pictures are in the encoder.
GstFlowReturn WaitFor(GstVideoEncoder* base, size_t count) {
  State& s = GetState(base);
  GST_VIDEO_ENCODER_STREAM_UNLOCK(base);
  GstFlowReturn flow;
  {
    std::unique_lock<std::mutex> lock(s.mutex);
    const bool ready =
        s.changed.wait_for(lock, std::chrono::seconds(2), [&s, count] {
          return s.waiting.size() <= count || s.flow != GST_FLOW_OK;
        });
    flow = s.flow;
    if (!ready) flow = s.flow = GST_FLOW_ERROR;
    if (!ready)
      GST_ELEMENT_ERROR(base, STREAM, ENCODE, ("The encoder does not answer"),
                        (nullptr));
  }
  GST_VIDEO_ENCODER_STREAM_LOCK(base);
  return flow;
}

// Called without the stream lock.
void Close(GstVideoEncoder* base) {
  State& s = GetState(base);
  s.stop = true;
  if (s.thread.joinable()) s.thread.join();
  s.channel.reset();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.waiting.clear();
}

AX_VENC_CHN_ATTR_T Attributes(const State& s, const Level& level, int rate) {
  const int width = s.info.width, height = s.info.height;
  AX_VENC_CHN_ATTR_T a = {};
  a.stVencAttr.enType = PT_H264;
  a.stVencAttr.u32MaxPicWidth = a.stVencAttr.u32PicWidthSrc = width;
  a.stVencAttr.u32MaxPicHeight = a.stVencAttr.u32PicHeightSrc = height;
  a.stVencAttr.enProfile = AX_VENC_H264_HIGH_PROFILE;
  a.stVencAttr.enLevel = level.value;
  a.stVencAttr.enLinkMode = AX_UNLINK_MODE;
  a.stVencAttr.enMemSource = AX_MEMORY_SOURCE_CMM;
  a.stVencAttr.u32BufSize = width * height * 3 / 2;
  a.stVencAttr.u8InFifoDepth = kMaxWaiting;
  a.stVencAttr.u8OutFifoDepth = kMaxWaiting;
  a.stRcAttr.enRcMode = AX_VENC_RC_MODE_H264CBR;
  a.stRcAttr.s32FirstFrameStartQp = -1;
  a.stRcAttr.stFrameRate.fSrcFrameRate = rate;
  a.stRcAttr.stFrameRate.fDstFrameRate = rate;
  AX_VENC_H264_CBR_T& cbr = a.stRcAttr.stH264Cbr;
  cbr.u32Gop = s.gop_size;
  cbr.u32StatTime = 1;
  cbr.u32BitRate = s.bitrate;
  cbr.u32MaxQp = cbr.u32MaxIQp = 51;
  cbr.u32MinQp = cbr.u32MinIQp = 10;
  cbr.u32MaxIprop = 40;
  cbr.u32MinIprop = 10;
  cbr.s32IntraQpDelta = -2;
  cbr.s32DeBreathQpDelta = -2;
  cbr.u32IdrQpDeltaRange = 10;
  a.stGopAttr.enGopMode = AX_VENC_GOPMODE_NORMALP;
  return a;
}

bool Open(GstVideoEncoder* base, AX_VENC_CHN_ATTR_T* attributes) {
  State& s = GetState(base);
  try {
    s.channel = std::make_unique<Channel>(attributes, s.info);
  } catch (const std::exception& e) {
    GST_ELEMENT_ERROR(base, RESOURCE, OPEN_WRITE, ("Cannot start the encoder"),
                      ("%s", e.what()));
    return false;
  }
  s.flow = GST_FLOW_OK;
  s.stop = false;
  s.thread = std::thread(Receive, base);
  return true;
}

gboolean SetFormat(GstVideoEncoder* base, GstVideoCodecState* input) {
  State& s = GetState(base);
  if (s.channel) WaitFor(base, 0);
  GST_VIDEO_ENCODER_STREAM_UNLOCK(base);
  Close(base);
  GST_VIDEO_ENCODER_STREAM_LOCK(base);

  s.info = input->info;
  const double rate = static_cast<double>(s.info.fps_n) / s.info.fps_d;
  const Level& level = FindLevel(s.info.width, s.info.height, rate);
  s.step = 1000000 / rate;
  AX_VENC_CHN_ATTR_T attributes =
      Attributes(s, level, std::max(1, static_cast<int>(rate + 0.5)));
  if (!Open(base, &attributes)) return FALSE;

  GstCaps* caps = gst_static_pad_template_get_caps(&source_template);
  caps = gst_caps_make_writable(caps);
  gst_caps_set_simple(caps, "level", G_TYPE_STRING, level.name, nullptr);
  gst_video_codec_state_unref(
      gst_video_encoder_set_output_state(base, caps, input));
  const GstClockTime one = s.step * GST_USECOND;
  gst_video_encoder_set_latency(base, one, kMaxWaiting * one);
  return gst_video_encoder_negotiate(base);
}

// Sends a picture that is in Axera's memory already.
AX_S32 Send(State* s, AX_VIDEO_FRAME_T picture) {
  AX_VIDEO_FRAME_INFO_T info = {};
  info.stVFrame = picture;
  info.stVFrame.u64PTS = s->time;
  return AX_VENC_SendFrame(s->channel->id(), &info, 1000);
}

AX_S32 SendCopy(State* s, GstBuffer* buffer) {
  GstVideoFrame from;
  if (!gst_video_frame_map(&from, &s->info, buffer, GST_MAP_READ))
    throw std::runtime_error("cannot read the picture");
  const PicturePool& pool = s->channel->copies();
  AX_VIDEO_FRAME_T to;
  try {
    to = pool.Get();
  } catch (...) {
    gst_video_frame_unmap(&from);
    throw;
  }
  uint8_t* out = pool.Data(to);
  for (int plane = 0; plane < 2; ++plane) {
    const auto* in =
        static_cast<const uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&from, plane));
    for (int y = 0; y < s->info.height >> plane; ++y, out += s->info.width)
      memcpy(out, in + y * GST_VIDEO_FRAME_PLANE_STRIDE(&from, plane),
             s->info.width);
  }
  gst_video_frame_unmap(&from);
  const AX_S32 result = Send(s, to);
  pool.Release(to);
  return result;
}

GstFlowReturn HandleFrame(GstVideoEncoder* base, GstVideoCodecFrame* frame) {
  State& s = GetState(base);
  const guint32 number = frame->system_frame_number;
  GstFlowReturn flow = WaitFor(base, kMaxWaiting - 1);
  if (flow == GST_FLOW_OK) {
    if (GST_VIDEO_CODEC_FRAME_IS_FORCE_KEYFRAME(frame))
      AX_VENC_RequestIDR(s.channel->id(), AX_TRUE);
    s.time += s.step;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      s.waiting.push_back({s.time, number});
    }
    try {
      const AX_VIDEO_FRAME_T* picture = ax::GetPicture(frame->input_buffer);
      GST_LOG_OBJECT(base, "picture %u%s", number, picture ? "" : ", copied");
      Check(picture ? Send(&s, *picture) : SendCopy(&s, frame->input_buffer),
            "AX_VENC_SendFrame");
    } catch (const std::exception& e) {
      GST_ELEMENT_ERROR(base, STREAM, ENCODE, ("Cannot encode a picture"),
                        ("%s", e.what()));
      flow = GST_FLOW_ERROR;
    }
  }
  // GStreamer keeps the frame, and with it the picture, until it is finished.
  gst_video_codec_frame_unref(frame);
  return flow;
}

GstFlowReturn Finish(GstVideoEncoder* base) {
  return GetState(base).channel ? WaitFor(base, 0) : GST_FLOW_OK;
}

gboolean Flush(GstVideoEncoder* base) {
  // The pictures in the encoder come out, but GStreamer has forgotten them.
  State& s = GetState(base);
  std::lock_guard<std::mutex> lock(s.mutex);
  s.waiting.clear();
  s.flow = GST_FLOW_OK;
  return TRUE;
}

gboolean Stop(GstVideoEncoder* base) {
  Close(base);
  return TRUE;
}

void SetProperty(GObject* object, guint id, const GValue* value,
                 GParamSpec* spec) {
  State& s = GetState(object);
  if (id == kPropBitrate) {
    s.bitrate = g_value_get_uint(value);
  } else if (id == kPropGopSize) {
    s.gop_size = g_value_get_uint(value);
  } else {
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
  }
}

void GetProperty(GObject* object, guint id, GValue* value, GParamSpec* spec) {
  const State& s = GetState(object);
  if (id == kPropBitrate) {
    g_value_set_uint(value, s.bitrate);
  } else if (id == kPropGopSize) {
    g_value_set_uint(value, s.gop_size);
  } else {
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
  }
}

void Finalize(GObject* object) {
  delete reinterpret_cast<AxH264Enc*>(object)->state;
  G_OBJECT_CLASS(ax_h264_enc_parent_class)->finalize(object);
}

}  // namespace

static void ax_h264_enc_class_init(AxH264EncClass* c) {
  GObjectClass* object = G_OBJECT_CLASS(c);
  object->set_property = SetProperty;
  object->get_property = GetProperty;
  object->finalize = Finalize;
  const auto flags = static_cast<GParamFlags>(
      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | GST_PARAM_MUTABLE_READY);
  g_object_class_install_property(
      object, kPropBitrate,
      g_param_spec_uint("bitrate", "Bitrate", "In kbit/s", 64, 100000,
                        kDefaultBitrate, flags));
  g_object_class_install_property(
      object, kPropGopSize,
      g_param_spec_uint("gop-size", "GOP size",
                        "Pictures from one key picture to the next", 1, 3600,
                        kDefaultGopSize, flags));
  GstElementClass* element = GST_ELEMENT_CLASS(c);
  gst_element_class_set_static_metadata(
      element, "Axera H.264 encoder", "Codec/Encoder/Video/Hardware",
      "The AX630C's H.264 encoder", "https://github.com/owhinata/llm630");
  gst_element_class_add_static_pad_template(element, &sink_template);
  gst_element_class_add_static_pad_template(element, &source_template);
  GstVideoEncoderClass* encoder = GST_VIDEO_ENCODER_CLASS(c);
  encoder->stop = Stop;
  encoder->set_format = SetFormat;
  encoder->handle_frame = HandleFrame;
  encoder->finish = Finish;
  encoder->flush = Flush;
}

static void ax_h264_enc_init(AxH264Enc* e) { e->state = new State; }
