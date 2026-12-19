// Shows the pictures and the objects in a web browser.
#ifndef APPS_CAMERA_DETECT_SRC_VIEWER_H_
#define APPS_CAMERA_DETECT_SRC_VIEWER_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "yolo.h"

// A small HTTP server without passwords or encryption. Every request for a
// picture waits for one that is newer than the browser's last.
class Viewer {
 public:
  // Throws an exception if it cannot listen there.
  Viewer(const std::string& address, int port);
  ~Viewer();
  Viewer(const Viewer&) = delete;
  Viewer& operator=(const Viewer&) = delete;

  // Whether a browser asked for a picture in the last second.
  bool watched() const;
  void Show(std::vector<uint8_t> jpeg, const std::vector<Detection>& found);

 private:
  struct Frame {
    uint64_t number;
    std::vector<uint8_t> jpeg;
    std::string objects;  // JSON
  };
  struct Client {
    int socket;
    std::atomic<bool> done{false};
    std::thread thread;
  };

  void Accept();
  void Serve(int socket);
  bool SendFrame(int socket, uint64_t after);

  int listener_;
  std::atomic<bool> stop_{false};
  std::atomic<int64_t> last_request_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::shared_ptr<Frame> frame_;
  uint64_t count_ = 0;
  std::vector<std::unique_ptr<Client>> clients_;  // only for Accept
  std::thread thread_;
};

#endif  // APPS_CAMERA_DETECT_SRC_VIEWER_H_
