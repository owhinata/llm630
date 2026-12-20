#include "camerasrc.h"

#include <ax_sys_api.h>
#include <gst/base/gstpushsrc.h>

#include <atomic>
#include <exception>
#include <memory>
#include <string>
#include <utility>

#include "axbuffer.h"
#include "camera.h"

GST_DEBUG_CATEGORY_STATIC(debug);
#define GST_CAT_DEFAULT debug

namespace {

constexpr int kWaitMs = 100;
constexpr int kMaxWaits = 30;
// From the middle of the exposure to the finished picture, about.
constexpr GstClockTime kLatency = 66 * GST_MSECOND;

// The SDK must stay until the camera is closed.
struct OpenCamera {
  OpenCamera(const std::string& tuning, int mains_hz)
      : sdk(ax::GetSdk()), camera(tuning, mains_hz) {}
  const std::shared_ptr<Sdk> sdk;
  Camera camera;
};

struct State {
  std::string tuning;
  int mains_hz = 50;
  // Each buffer holds it, too, so the camera stays open until the last one has
  // given its picture back.
  std::shared_ptr<OpenCamera> open;
  std::atomic<bool> stop{false};
  bool first = true;
  AX_U64 next = 0;
};

}  // namespace

struct AxCameraSrc {
  GstPushSrc base;
  State* state;
};
struct AxCameraSrcClass {
  GstPushSrcClass base;
};
G_DEFINE_TYPE_WITH_CODE(AxCameraSrc, ax_camera_src, GST_TYPE_PUSH_SRC,
                        GST_DEBUG_CATEGORY_INIT(debug, "axcamerasrc", 0,
                                                "axcamerasrc"))

namespace {

enum { kPropTuning = 1, kPropMains };

GstStaticPadTemplate source_template = GST_STATIC_PAD_TEMPLATE(
    "src", GST_PAD_SRC, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw, format=NV12, width=3840, height=2160, "
                    "framerate=30/1, interlace-mode=progressive, "
                    "pixel-aspect-ratio=1/1"));

State& GetState(gpointer object) {
  return *reinterpret_cast<AxCameraSrc*>(object)->state;
}

gboolean Start(GstBaseSrc* base) {
  State& s = GetState(base);
  s.first = true;
  try {
    s.open = std::make_shared<OpenCamera>(s.tuning, s.mains_hz);
  } catch (const std::exception& e) {
    GST_ELEMENT_ERROR(base, RESOURCE, OPEN_READ, ("Cannot start the camera"),
                      ("%s", e.what()));
    return FALSE;
  }
  return TRUE;
}

gboolean Stop(GstBaseSrc* base) {
  GetState(base).open.reset();
  return TRUE;
}

gboolean Unlock(GstBaseSrc* base) {
  GetState(base).stop = true;
  return TRUE;
}

gboolean UnlockStop(GstBaseSrc* base) {
  GetState(base).stop = false;
  return TRUE;
}

gboolean Query(GstBaseSrc* base, GstQuery* query) {
  if (GST_QUERY_TYPE(query) == GST_QUERY_LATENCY) {
    gst_query_set_latency(query, TRUE, kLatency, GST_CLOCK_TIME_NONE);
    return TRUE;
  }
  return GST_BASE_SRC_CLASS(ax_camera_src_parent_class)->query(base, query);
}

GstFlowReturn Create(GstPushSrc* base, GstBuffer** result) {
  State& s = GetState(base);
  AX_IMG_INFO_T picture = {};
  for (int i = 0; !s.open->camera.Get(&picture, kWaitMs); ++i) {
    if (s.stop) return GST_FLOW_FLUSHING;
    if (i == kMaxWaits) {
      GST_ELEMENT_ERROR(base, RESOURCE, READ, ("The camera sends no pictures"),
                        (nullptr));
      return GST_FLOW_ERROR;
    }
  }
  const AX_VIDEO_FRAME_T& frame = picture.tFrameInfo.stVFrame;
  GstBuffer* buffer = ax::Wrap(frame, s.open->sdk, [open = s.open, picture] {
    open->camera.Release(picture);
  });

  // The camera's times are on the SDK's clock, in microseconds.
  AX_U64 now = 0;
  AX_SYS_GetCurPTS(&now);
  const GstClockTime age =
      now > frame.u64PTS ? (now - frame.u64PTS) * GST_USECOND : 0;
  if (GstClock* clock = gst_element_get_clock(GST_ELEMENT(base))) {
    const GstClockTime running = gst_clock_get_time(clock) -
                                 gst_element_get_base_time(GST_ELEMENT(base));
    GST_BUFFER_PTS(buffer) = running > age ? running - age : 0;
    gst_object_unref(clock);
  }
  GST_BUFFER_DURATION(buffer) = GST_SECOND / 30;
  GST_BUFFER_OFFSET(buffer) = frame.u64SeqNum;
  if (s.first) {
    s.first = false;
  } else if (frame.u64SeqNum != s.next) {
    GST_WARNING_OBJECT(base, "%" G_GUINT64_FORMAT " pictures are missing",
                       static_cast<guint64>(frame.u64SeqNum - s.next));
    GST_BUFFER_FLAG_SET(buffer, GST_BUFFER_FLAG_DISCONT);
  }
  s.next = frame.u64SeqNum + 1;
  GST_LOG_OBJECT(base,
                 "picture %" G_GUINT64_FORMAT ", %" GST_TIME_FORMAT " old",
                 static_cast<guint64>(frame.u64SeqNum), GST_TIME_ARGS(age));
  *result = buffer;
  return GST_FLOW_OK;
}

void SetProperty(GObject* object, guint id, const GValue* value,
                 GParamSpec* spec) {
  if (id == kPropTuning) {
    const char* text = g_value_get_string(value);
    GetState(object).tuning = text ? text : "";
  } else if (id == kPropMains) {
    GetState(object).mains_hz = g_value_get_int(value);
  } else {
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
  }
}

void GetProperty(GObject* object, guint id, GValue* value, GParamSpec* spec) {
  if (id == kPropTuning) {
    g_value_set_string(value, GetState(object).tuning.c_str());
  } else if (id == kPropMains) {
    g_value_set_int(value, GetState(object).mains_hz);
  } else {
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
  }
}

void Finalize(GObject* object) {
  delete reinterpret_cast<AxCameraSrc*>(object)->state;
  G_OBJECT_CLASS(ax_camera_src_parent_class)->finalize(object);
}

}  // namespace

static void ax_camera_src_class_init(AxCameraSrcClass* c) {
  GObjectClass* object = G_OBJECT_CLASS(c);
  object->set_property = SetProperty;
  object->get_property = GetProperty;
  object->finalize = Finalize;
  g_object_class_install_property(
      object, kPropTuning,
      g_param_spec_string(
          "tuning", "Tuning",
          "File with ISP settings; empty: those in the sensor's library", "",
          static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                   GST_PARAM_MUTABLE_READY)));
  g_object_class_install_property(
      object, kPropMains,
      g_param_spec_int(
          "mains-frequency", "Mains frequency",
          "50 or 60 Hz, to avoid the stripes that lamps cause; 0: ignore", 0,
          60, 50,
          static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                   GST_PARAM_MUTABLE_READY)));
  GstElementClass* element = GST_ELEMENT_CLASS(c);
  gst_element_class_set_static_metadata(
      element, "Axera camera source", "Source/Video/Hardware",
      "Pictures of the SC850SL through the AX630C's ISP",
      "https://github.com/owhinata/llm630");
  gst_element_class_add_static_pad_template(element, &source_template);
  GstBaseSrcClass* source = GST_BASE_SRC_CLASS(c);
  source->start = Start;
  source->stop = Stop;
  source->unlock = Unlock;
  source->unlock_stop = UnlockStop;
  source->query = Query;
  GST_PUSH_SRC_CLASS(c)->create = Create;
}

static void ax_camera_src_init(AxCameraSrc* s) {
  s->state = new State;
  gst_base_src_set_live(GST_BASE_SRC(s), TRUE);
  gst_base_src_set_format(GST_BASE_SRC(s), GST_FORMAT_TIME);
}
