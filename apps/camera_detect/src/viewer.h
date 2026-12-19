// Shows the video and the objects in a web browser.
#ifndef APPS_CAMERA_DETECT_SRC_VIEWER_H_
#define APPS_CAMERA_DETECT_SRC_VIEWER_H_

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "yolo.h"

// A small HTTP server without passwords or encryption. A browser gets the video
// as one endless reply, made of parts: the length of the description (4 bytes),
// the length of the MP4 data (4 bytes), the description (JSON), the MP4 data.
class Viewer {
 public:
  // Throws an exception if it cannot listen there.
  Viewer(const std::string& address, int port, int width, int height);
  ~Viewer();
  Viewer(const Viewer&) = delete;
  Viewer& operator=(const Viewer&) = delete;

  // Whether a browser wants pictures.
  bool watched() const { return watchers_ > 0; }
  // Whether the next picture must be a key picture, for a browser that has none
  // yet. Forgets it.
  bool TakeKeyRequest() { return need_key_.exchange(false); }
  // Adds an H.264 picture. `time` is in microseconds.
  void Show(const uint8_t* data, size_t size, uint64_t time,
            const std::vector<Detection>& found);

 private:
  struct Client {
    int socket;
    std::atomic<bool> done{false};
    std::thread thread;
    bool watching = false;
    bool waits_for_key = true;
    std::deque<std::shared_ptr<const std::string>> parts;  // to send
  };

  void Accept();
  void Serve(Client* client);
  void SendVideo(Client* client);

  int listener_;
  std::atomic<bool> stop_{false};
  const int width_, height_;
  std::atomic<int> watchers_{0};
  std::atomic<bool> need_key_{false};
  std::mutex mutex_;  // for everything below
  std::condition_variable changed_;
  std::vector<std::unique_ptr<Client>> clients_;
  std::shared_ptr<const std::string> header_;
  uint32_t count_ = 0;
  uint64_t last_time_ = 0;  // microseconds
  uint64_t next_tick_ = 0;
  std::thread thread_;
};

#endif  // APPS_CAMERA_DETECT_SRC_VIEWER_H_
