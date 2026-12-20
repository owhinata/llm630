#include "viewers.h"

#include <gst/sdp/sdp.h>
#include <gst/video/video.h>
#define GST_USE_UNSTABLE_API
#include <gst/webrtc/webrtc.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {

constexpr size_t kMaxViewers = 4;
constexpr goffset kMaxOffer = 64 * 1024;
constexpr int kConnectSeconds = 20;
// Key pictures are much larger than others. Wi-Fi loses packets when they come
// all at once, so they are sent at this multiple of the video's rate.
constexpr int kPace = 2;

void Reply(SoupServerMessage* message, guint status, const char* type,
           const std::string& body) {
  soup_server_message_set_status(message, status, nullptr);
  soup_message_headers_append(soup_server_message_get_response_headers(message),
                              "Cache-Control", "no-store");
  soup_server_message_set_response(message, type, SOUP_MEMORY_COPY, body.data(),
                                   body.size());
}

struct Codec {
  int payload = -1;     // the number that the browser chose for it
  std::string profile;  // profile-level-id
};

// Finds H.264 in the browser's offer. Our encoder makes High profile; if the
// browser does not list it, we take what there is: browsers play it anyway.
Codec FindH264(const GstSDPMessage* offer) {
  Codec best;
  int best_rank = 0;
  for (guint m = 0; m < gst_sdp_message_medias_len(offer); ++m) {
    const GstSDPMedia* media = gst_sdp_message_get_media(offer, m);
    if (strcmp(gst_sdp_media_get_media(media), "video")) continue;
    for (guint f = 0; f < gst_sdp_media_formats_len(media); ++f) {
      const int payload = atoi(gst_sdp_media_get_format(media, f));
      GstCaps* caps = gst_sdp_media_get_caps_from_media(media, payload);
      if (!caps) continue;
      const GstStructure* s = gst_caps_get_structure(caps, 0);
      const char* name = gst_structure_get_string(s, "encoding-name");
      const char* mode = gst_structure_get_string(s, "packetization-mode");
      const char* profile = gst_structure_get_string(s, "profile-level-id");
      if (name && !g_ascii_strcasecmp(name, "H264") && mode &&
          !strcmp(mode, "1")) {
        const int rank = profile && !strncmp(profile, "64", 2) ? 2 : 1;
        if (rank > best_rank) {
          best_rank = rank;
          best = {payload, profile ? profile : "42e01f"};
        }
      }
      gst_caps_unref(caps);
    }
  }
  return best;
}

// webrtcbin makes up the number (SSRC) of a stream that has not started yet,
// and sends with another one. Without the number, browsers take the one they
// get.
void RemoveSources(GstSDPMessage* answer) {
  for (guint m = 0; m < gst_sdp_message_medias_len(answer); ++m) {
    auto* media =
        const_cast<GstSDPMedia*>(gst_sdp_message_get_media(answer, m));
    for (guint i = gst_sdp_media_attributes_len(media); i-- > 0;) {
      const char* key = gst_sdp_media_get_attribute(media, i)->key;
      if (g_str_has_prefix(key, "ssrc"))
        gst_sdp_media_remove_attribute(media, i);
    }
  }
}

// Sends the packets of a picture one by one, in the thread of the queue.
class Pacer {
 public:
  explicit Pacer(int bitrate) : rate_(kPace * bitrate) {}

  static GstPadProbeReturn OnPackets(GstPad* pad, GstPadProbeInfo* info,
                                     gpointer self) {
    GstBufferList* list = gst_pad_probe_info_get_buffer_list(info);
    for (guint i = 0; i < gst_buffer_list_length(list); ++i) {
      GstBuffer* packet = gst_buffer_list_get(list, i);
      static_cast<Pacer*>(self)->Wait(gst_buffer_get_size(packet));
      GST_PAD_PROBE_INFO_FLOW_RETURN(info) =
          gst_pad_push(pad, gst_buffer_ref(packet));
      if (GST_PAD_PROBE_INFO_FLOW_RETURN(info) != GST_FLOW_OK) break;
    }
    gst_buffer_list_unref(list);
    return GST_PAD_PROBE_HANDLED;
  }

 private:
  void Wait(gsize bytes) {
    const gint64 now = g_get_monotonic_time();
    if (next_ > now + 1000) g_usleep(next_ - now);
    next_ = std::max(next_, now) + 8000 * static_cast<gint64>(bytes) / rate_;
  }
  const int rate_;   // kbit/s
  gint64 next_ = 0;  // microseconds
};

}  // namespace

// The elements of one connection:
//   tee ! queue ! rtph264pay ! capssetter ! queue ! webrtcbin
class Viewers::Viewer {
 public:
  Viewer(Pipeline* pipeline, int bitrate, std::string path, const Codec& codec,
         GstSDPMessage* offer, SoupServerMessage* message)
      : pipeline_(pipeline),
        path_(std::move(path)),
        message_(SOUP_SERVER_MESSAGE(g_object_ref(message))),
        started_(g_get_monotonic_time()) {
    const std::string payload = std::to_string(codec.payload);
    GError* error = nullptr;
    // webrtcbin compares the video's description with the offer, so it gets the
    // profile from there.
    bin_ = gst_parse_bin_from_description(
        ("queue name=in max-size-buffers=30 max-size-bytes=0 max-size-time=0 "
         "leaky=downstream ! rtph264pay config-interval=-1 "
         "aggregate-mode=zero-latency pt=" +
         payload +
         " ! capssetter join=false caps=application/x-rtp,profile-level-id="
         "(string)" +
         codec.profile +
         " ! queue name=paced max-size-buffers=0 max-size-bytes=0 "
         "max-size-time=1000000000 ! webrtcbin name=connection "
         "bundle-policy=max-bundle latency=0")
            .c_str(),
        FALSE, &error);
    if (error) {
      const std::string text = error->message;
      g_error_free(error);
      g_object_unref(message_);
      gst_sdp_message_free(offer);
      throw std::runtime_error(text);
    }
    gst_object_ref_sink(bin_);
    GstElement* in = gst_bin_get_by_name(GST_BIN(bin_), "in");
    GstPad* pad = gst_element_get_static_pad(in, "sink");
    gst_element_add_pad(bin_, gst_ghost_pad_new("sink", pad));
    gst_object_unref(pad);
    gst_object_unref(in);
    connection_ = gst_bin_get_by_name(GST_BIN(bin_), "connection");
    SetUpSending();
    GstElement* paced = gst_bin_get_by_name(GST_BIN(bin_), "paced");
    pad = gst_element_get_static_pad(paced, "src");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER_LIST, Pacer::OnPackets,
                      new Pacer(bitrate),
                      [](gpointer p) { delete static_cast<Pacer*>(p); });
    gst_object_unref(pad);
    gst_object_unref(paced);

    soup_server_message_pause(message_);
    gst_bin_add(GST_BIN(pipeline_->pipeline()), bin_);
    gst_element_sync_state_with_parent(bin_);

    GstWebRTCSessionDescription* description =
        gst_webrtc_session_description_new(GST_WEBRTC_SDP_TYPE_OFFER, offer);
    g_signal_emit_by_name(connection_, "set-remote-description", description,
                          nullptr);
    gst_webrtc_session_description_free(description);
    GstPromise* promise = gst_promise_new_with_change_func(
        OnAnswer, gst_object_ref(connection_), gst_object_unref);
    g_signal_emit_by_name(connection_, "create-answer", nullptr, promise);
  }

  ~Viewer() {
    if (message_) {
      Reply(message_, SOUP_STATUS_INTERNAL_SERVER_ERROR, "text/plain",
            "no connection\n");
      Resume();
    }
    if (tee_pad_) {
      // Between two pictures
      GstPad* sink = gst_element_get_static_pad(bin_, "sink");
      std::atomic<bool> done{false};
      struct Cut {
        GstPad* sink;
        std::atomic<bool>* done;
      } cut = {sink, &done};
      gst_pad_add_probe(
          tee_pad_, GST_PAD_PROBE_TYPE_IDLE,
          [](GstPad* pad, GstPadProbeInfo*, gpointer data) {
            auto* c = static_cast<Cut*>(data);
            if (!*c->done) {
              gst_pad_unlink(pad, c->sink);
              *c->done = true;
            }
            return GST_PAD_PROBE_REMOVE;
          },
          &cut, nullptr);
      while (!done) g_usleep(500);
      gst_object_unref(sink);
      gst_element_release_request_pad(pipeline_->tee(), tee_pad_);
      gst_object_unref(tee_pad_);
    }
    gst_element_set_state(bin_, GST_STATE_NULL);
    gst_bin_remove(GST_BIN(pipeline_->pipeline()), bin_);
    gst_object_unref(connection_);
    gst_object_unref(bin_);
  }
  Viewer(const Viewer&) = delete;
  Viewer& operator=(const Viewer&) = delete;

  // Returns false when the connection has ended.
  bool Update() {
    GstWebRTCPeerConnectionState state;
    GstWebRTCICEGatheringState gathering;
    g_object_get(connection_, "connection-state", &state, "ice-gathering-state",
                 &gathering, nullptr);
    if (message_ && gathering == GST_WEBRTC_ICE_GATHERING_STATE_COMPLETE)
      SendAnswer();
    if (!tee_pad_ && state == GST_WEBRTC_PEER_CONNECTION_STATE_CONNECTED)
      StartVideo();
    if (state == GST_WEBRTC_PEER_CONNECTION_STATE_FAILED ||
        state == GST_WEBRTC_PEER_CONNECTION_STATE_CLOSED)
      return false;
    const gint64 age = g_get_monotonic_time() - started_;
    return tee_pad_ || age < kConnectSeconds * G_USEC_PER_SEC;
  }

  bool watching() const { return tee_pad_ != nullptr; }

 private:
  // Only sends, and sends lost packets again.
  void SetUpSending() {
    GArray* list = nullptr;
    g_signal_emit_by_name(connection_, "get-transceivers", &list);
    for (guint i = 0; list && i < list->len; ++i)
      g_object_set(g_array_index(list, GstWebRTCRTPTransceiver*, i),
                   "direction", GST_WEBRTC_RTP_TRANSCEIVER_DIRECTION_SENDONLY,
                   "do-nack", TRUE, nullptr);
    if (list) g_array_unref(list);
  }

  // Runs in a thread of webrtcbin.
  static void OnAnswer(GstPromise* promise, gpointer connection) {
    const GstStructure* reply = gst_promise_get_reply(promise);
    GstWebRTCSessionDescription* answer = nullptr;
    if (reply)
      gst_structure_get(reply, "answer", GST_TYPE_WEBRTC_SESSION_DESCRIPTION,
                        &answer, nullptr);
    if (answer) {
      g_signal_emit_by_name(connection, "set-local-description", answer,
                            nullptr);
      gst_webrtc_session_description_free(answer);
    }
    gst_promise_unref(promise);
  }

  // With all network addresses of the board, so that nothing has to follow.
  void SendAnswer() {
    GstWebRTCSessionDescription* answer = nullptr;
    g_object_get(connection_, "local-description", &answer, nullptr);
    if (!answer) return;
    RemoveSources(answer->sdp);
    gchar* text = gst_sdp_message_as_text(answer->sdp);
    Reply(message_, SOUP_STATUS_CREATED, "application/sdp", text);
    g_free(text);
    gst_webrtc_session_description_free(answer);
    soup_message_headers_append(
        soup_server_message_get_response_headers(message_), "Location",
        path_.c_str());
    Resume();
  }

  void Resume() {
    soup_server_message_unpause(message_);
    g_object_unref(message_);
    message_ = nullptr;
  }

  void StartVideo() {
    tee_pad_ = gst_element_request_pad_simple(pipeline_->tee(), "src_%u");
    GstPad* sink = gst_element_get_static_pad(bin_, "sink");
    gst_pad_link(tee_pad_, sink);
    // The browser can only start with a key picture.
    gst_pad_send_event(tee_pad_, gst_video_event_new_upstream_force_key_unit(
                                     GST_CLOCK_TIME_NONE, TRUE, 0));
    gst_object_unref(sink);
  }

  Pipeline* const pipeline_;
  const std::string path_;
  SoupServerMessage* message_;  // until the answer is sent
  const gint64 started_;
  GstElement* bin_ = nullptr;
  GstElement* connection_ = nullptr;
  GstPad* tee_pad_ = nullptr;  // since the connection exists
};

Viewers::Viewers(Pipeline* pipeline, int bitrate, const std::string& page,
                 const std::string& address, int port)
    : pipeline_(pipeline), bitrate_(bitrate) {
  std::ifstream file(page);
  page_.assign(std::istreambuf_iterator<char>(file),
               std::istreambuf_iterator<char>());
  if (page_.empty()) throw std::runtime_error("cannot read " + page);
  server_ = soup_server_new(nullptr, nullptr);
  soup_server_add_handler(server_, "/", OnPage, this, nullptr);
  soup_server_add_handler(server_, "/whep", OnWhep, this, nullptr);
  GSocketAddress* where =
      g_inet_socket_address_new_from_string(address.c_str(), port);
  GError* error = nullptr;
  if (!where ||
      !soup_server_listen(server_, where,
                          static_cast<SoupServerListenOptions>(0), &error)) {
    const std::string text = error ? error->message : "not an address";
    g_clear_error(&error);
    g_clear_object(&where);
    g_object_unref(server_);
    throw std::runtime_error("cannot listen on " + address + ":" +
                             std::to_string(port) + ": " + text);
  }
  g_object_unref(where);
  timer_ = g_timeout_add(50, OnTimer, this);
}

Viewers::~Viewers() {
  g_source_remove(timer_);
  viewers_.clear();
  soup_server_disconnect(server_);
  g_object_unref(server_);
  pipeline_->SetViewers(0);
}

void Viewers::OnPage(SoupServer*, SoupServerMessage* message, const char* path,
                     GHashTable*, gpointer self) {
  const char* method = soup_server_message_get_method(message);
  if (strcmp(path, "/")) {
    Reply(message, SOUP_STATUS_NOT_FOUND, "text/plain", "not found\n");
  } else if (method != SOUP_METHOD_GET && method != SOUP_METHOD_HEAD) {
    Reply(message, SOUP_STATUS_METHOD_NOT_ALLOWED, "text/plain", "\n");
  } else {
    Reply(message, SOUP_STATUS_OK, "text/html; charset=utf-8",
          static_cast<Viewers*>(self)->page_);
  }
}

void Viewers::OnWhep(SoupServer*, SoupServerMessage* message, const char* path,
                     GHashTable*, gpointer self) {
  auto* v = static_cast<Viewers*>(self);
  const char* method = soup_server_message_get_method(message);
  if (method == SOUP_METHOD_DELETE) {
    const bool known = v->viewers_.erase(path) > 0;
    v->UpdateCount();
    Reply(message, known ? SOUP_STATUS_OK : SOUP_STATUS_NOT_FOUND, "text/plain",
          "\n");
  } else if (method == SOUP_METHOD_POST && !strcmp(path, "/whep")) {
    v->Add(message);
  } else {
    Reply(message, SOUP_STATUS_METHOD_NOT_ALLOWED, "text/plain", "\n");
  }
}

void Viewers::Add(SoupServerMessage* message) {
  // A page of another web site cannot send this type without asking us first.
  const char* type = soup_message_headers_get_content_type(
      soup_server_message_get_request_headers(message), nullptr);
  SoupMessageBody* body = soup_server_message_get_request_body(message);
  if (!type || strcmp(type, "application/sdp") || body->length > kMaxOffer) {
    Reply(message, SOUP_STATUS_UNSUPPORTED_MEDIA_TYPE, "text/plain",
          "not an offer\n");
    return;
  }
  if (viewers_.size() >= kMaxViewers) {
    Reply(message, SOUP_STATUS_SERVICE_UNAVAILABLE, "text/plain",
          "too many viewers\n");
    return;
  }
  GstSDPMessage* offer = nullptr;
  gst_sdp_message_new(&offer);
  const bool parsed =
      gst_sdp_message_parse_buffer(reinterpret_cast<const guint8*>(body->data),
                                   body->length, offer) == GST_SDP_OK;
  const Codec codec = parsed ? FindH264(offer) : Codec();
  if (codec.payload < 0) {
    gst_sdp_message_free(offer);
    Reply(message, SOUP_STATUS_NOT_ACCEPTABLE, "text/plain",
          "the browser does not offer H.264\n");
    return;
  }
  gchar* id = g_uuid_string_random();
  const std::string path = std::string("/whep/") + id;
  g_free(id);
  try {
    viewers_[path] = std::make_unique<Viewer>(pipeline_, bitrate_, path, codec,
                                              offer, message);
  } catch (const std::exception& e) {
    viewers_.erase(path);
    Reply(message, SOUP_STATUS_INTERNAL_SERVER_ERROR, "text/plain",
          std::string(e.what()) + "\n");
  }
}

gboolean Viewers::OnTimer(gpointer self) {
  auto* v = static_cast<Viewers*>(self);
  for (auto i = v->viewers_.begin(); i != v->viewers_.end();)
    i = i->second->Update() ? std::next(i) : v->viewers_.erase(i);
  v->UpdateCount();
  return G_SOURCE_CONTINUE;
}

void Viewers::UpdateCount() {
  int count = 0;
  for (const auto& v : viewers_) count += v.second->watching();
  pipeline_->SetViewers(count);
}
