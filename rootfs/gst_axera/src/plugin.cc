#include <gst/gst.h>

#include "camerasrc.h"
#include "h264enc.h"

namespace {
gboolean Init(GstPlugin* plugin) {
  return gst_element_register(plugin, "axcamerasrc", GST_RANK_NONE,
                              ax_camera_src_get_type()) &&
         gst_element_register(plugin, "axh264enc", GST_RANK_NONE,
                              ax_h264_enc_get_type());
}
}  // namespace

#define PACKAGE "llm630"
GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, axera,
                  "Camera and video encoder of Axera's AX630C", Init, "1.0",
                  GST_LICENSE_UNKNOWN, "llm630",
                  "https://github.com/owhinata/llm630")
