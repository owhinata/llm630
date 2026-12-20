// Shows the video in web browsers: a web server for the page, and one WebRTC
// connection per browser.
#ifndef APPS_WEBRTC_DETECT_SRC_VIEWERS_H_
#define APPS_WEBRTC_DETECT_SRC_VIEWERS_H_

#include <gst/gst.h>
#include <libsoup/soup.h>

#include <map>
#include <memory>
#include <string>

#include "pipeline.h"

// Everything here runs in the main loop's thread, if not said otherwise.
//
// The browser sends its offer with POST /whep and gets the answer as the reply
// (WHEP, the WebRTC-HTTP egress protocol). DELETE on the address in the reply
// ends the connection. The video itself goes by UDP between the board's
// network address and the browser.
class Viewers {
 public:
  // `page` is the file for the browser.
  // `bitrate` is the video's in kbit/s.
  Viewers(Pipeline* pipeline, int bitrate, const std::string& page,
          const std::string& address, int port);
  ~Viewers();
  Viewers(const Viewers&) = delete;
  Viewers& operator=(const Viewers&) = delete;

 private:
  class Viewer;
  static void OnPage(SoupServer*, SoupServerMessage* message, const char* path,
                     GHashTable*, gpointer self);
  static void OnWhep(SoupServer*, SoupServerMessage* message, const char* path,
                     GHashTable*, gpointer self);
  static gboolean OnTimer(gpointer self);
  void Add(SoupServerMessage* message);
  void UpdateCount();

  Pipeline* const pipeline_;
  const int bitrate_;
  std::string page_;
  SoupServer* server_ = nullptr;
  guint timer_ = 0;
  std::map<std::string, std::unique_ptr<Viewer>> viewers_;
};

#endif  // APPS_WEBRTC_DETECT_SRC_VIEWERS_H_
