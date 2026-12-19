#include "viewer.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace {

constexpr size_t kMaxClients = 8;
constexpr size_t kMaxRequest = 8192;

constexpr char kPage[] = R"(<!DOCTYPE html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>camera_detect</title>
<style>
body { margin: 0; background: #111; color: #ddd; font: 16px sans-serif; }
canvas { display: block; max-width: 100%; max-height: calc(100vh - 3.5em);
         margin: auto; }
p { margin: 0; padding: .8em; text-align: center; }
</style>
<canvas id="view" width="1280" height="720"></canvas>
<p id="status">Waiting for the camera</p>
<script>
const canvas = document.getElementById('view');
const status = document.getElementById('status');
const context = canvas.getContext('2d');
const sleep = ms => new Promise(done => setTimeout(done, ms));
let after = 0, shown = [];

function draw(picture, objects) {
  if (canvas.width != picture.width || canvas.height != picture.height) {
    canvas.width = picture.width;
    canvas.height = picture.height;
  }
  context.drawImage(picture, 0, 0);
  context.font = '18px sans-serif';
  context.textBaseline = 'top';
  context.lineWidth = 2;
  for (const o of objects) {
    const [left, top, right, bottom] = o.box.map(
        (v, i) => v * (i % 2 ? canvas.height : canvas.width));
    const text = `${o.name} ${Math.round(o.score * 100)}%`;
    const y = Math.max(0, top - 22);
    context.strokeStyle = context.fillStyle = '#0f0';
    context.strokeRect(left, top, right - left, bottom - top);
    context.fillRect(left - 1, y, context.measureText(text).width + 8, 22);
    context.fillStyle = '#000';
    context.fillText(text, left + 3, y + 3);
  }
}

async function run() {
  for (;;) {
    if (document.hidden) {
      await sleep(200);
      continue;
    }
    try {
      const reply = await fetch(`/frame?after=${after}`, {cache: 'no-store'});
      if (reply.status == 204) continue;
      if (!reply.ok) throw new Error(reply.status);
      after = reply.headers.get('X-Number');
      const objects = JSON.parse(reply.headers.get('X-Objects'));
      const picture = await createImageBitmap(await reply.blob());
      draw(picture, objects);
      picture.close();
      const now = performance.now();
      shown.push(now);
      shown = shown.filter(t => now - t <= 2000);
      const seconds = (now - shown[0]) / 1000;
      const rate = seconds ? ((shown.length - 1) / seconds).toFixed(0) : '-';
      status.textContent = `${rate} pictures per second, ` +
          `${objects.length} object${objects.length == 1 ? '' : 's'}`;
    } catch (error) {
      status.textContent = 'No connection to the board';
      after = 0;
      shown = [];
      await sleep(1000);
    }
  }
}
run();
</script>
)";

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool SendAll(int socket, const void* data, size_t size) {
  const char* p = static_cast<const char*>(data);
  while (size) {
    const ssize_t n = send(socket, p, size, MSG_NOSIGNAL);
    if (n <= 0) return false;
    p += n;
    size -= n;
  }
  return true;
}

bool Reply(int socket, const char* status, const std::string& headers,
           const void* body, size_t size) {
  const std::string head = std::string("HTTP/1.1 ") + status + "\r\n" +
                           headers + "Cache-Control: no-store\r\n" +
                           "Content-Length: " + std::to_string(size) +
                           "\r\n\r\n";
  return SendAll(socket, head.data(), head.size()) &&
         SendAll(socket, body, size);
}

}  // namespace

Viewer::Viewer(const std::string& address, int port) : last_request_(-100000) {
  sockaddr_in where = {};
  where.sin_family = AF_INET;
  where.sin_port = htons(port);
  if (inet_pton(AF_INET, address.c_str(), &where.sin_addr) != 1)
    throw std::runtime_error(address + " is not an IPv4 address");
  listener_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  const int on = 1;
  setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  if (listener_ < 0 ||
      bind(listener_, reinterpret_cast<sockaddr*>(&where), sizeof(where)) ||
      listen(listener_, 8))
    throw std::runtime_error("cannot listen on " + address + ":" +
                             std::to_string(port) + ": " + strerror(errno));
  fprintf(stderr, "showing the picture on http://%s:%d/\n", address.c_str(),
          port);
  thread_ = std::thread(&Viewer::Accept, this);
}

Viewer::~Viewer() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  changed_.notify_all();
  thread_.join();
  for (const auto& c : clients_) {
    shutdown(c->socket, SHUT_RDWR);
    c->thread.join();
    close(c->socket);
  }
  close(listener_);
}

bool Viewer::watched() const { return Now() - last_request_ < 1000; }

void Viewer::Show(std::vector<uint8_t> jpeg,
                  const std::vector<Detection>& found) {
  auto frame = std::make_shared<Frame>();
  frame->jpeg = std::move(jpeg);
  frame->objects = "[";
  for (const Detection& d : found) {
    char text[160];
    snprintf(text, sizeof(text),
             "%s{\"name\":\"%s\",\"score\":%.2f,\"box\":[%.4f,%.4f,%.4f,%.4f]}",
             frame->objects.size() > 1 ? "," : "", LabelName(d.label), d.score,
             d.left, d.top, d.right, d.bottom);
    frame->objects += text;
  }
  frame->objects += "]";
  {
    std::lock_guard<std::mutex> lock(mutex_);
    frame->number = ++count_;
    frame_ = std::move(frame);
  }
  changed_.notify_all();
}

void Viewer::Accept() {
  while (!stop_) {
    pollfd p = {listener_, POLLIN, 0};
    const bool ready = poll(&p, 1, 200) > 0;
    for (auto c = clients_.begin(); c != clients_.end();) {
      if ((*c)->done) {
        (*c)->thread.join();
        close((*c)->socket);
        c = clients_.erase(c);
      } else {
        ++c;
      }
    }
    if (!ready) continue;
    const int s = accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
    if (s < 0) continue;
    if (clients_.size() >= kMaxClients) {
      close(s);
      continue;
    }
    const int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    // A silent browser must not keep its place.
    const timeval limit = {10, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    auto client = std::make_unique<Client>();
    Client* const c = client.get();
    c->socket = s;
    c->thread = std::thread([this, c] {
      Serve(c->socket);
      shutdown(c->socket, SHUT_RDWR);
      c->done = true;
    });
    clients_.push_back(std::move(client));
  }
}

void Viewer::Serve(int socket) {
  std::string input;
  while (!stop_) {
    size_t end;
    while ((end = input.find("\r\n\r\n")) == std::string::npos) {
      char buffer[2048];
      const ssize_t n = recv(socket, buffer, sizeof(buffer), 0);
      if (n <= 0 || input.size() + n > kMaxRequest) return;
      input.append(buffer, n);
    }
    const std::string line = input.substr(0, input.find("\r\n"));
    input.erase(0, end + 4);

    const std::string frame = "GET /frame?after=";
    bool sent;
    if (line.compare(0, frame.size(), frame) == 0) {
      sent = SendFrame(socket, strtoull(&line[frame.size()], nullptr, 10));
    } else if (line.compare(0, 6, "GET / ") == 0) {
      sent = Reply(socket, "200 OK", "Content-Type: text/html\r\n", kPage,
                   sizeof(kPage) - 1);
    } else {
      // The request may have a body, which is not read, so close.
      Reply(socket, "404 Not Found", "Connection: close\r\n", "", 0);
      return;
    }
    if (!sent) return;
  }
}

bool Viewer::SendFrame(int socket, uint64_t after) {
  last_request_ = Now();
  std::shared_ptr<Frame> frame;
  {
    std::unique_lock<std::mutex> lock(mutex_);
    // Without a browser no pictures are made, so the stored one may be old.
    const uint64_t old = after ? after : count_;
    changed_.wait_for(lock, std::chrono::milliseconds(900), [&] {
      return stop_ || (frame_ && frame_->number != old);
    });
    if (frame_ && frame_->number != old) frame = frame_;
  }
  if (!frame) return Reply(socket, "204 No Content", "", "", 0);
  return Reply(
      socket, "200 OK",
      "Content-Type: image/jpeg\r\nX-Number: " + std::to_string(frame->number) +
          "\r\nX-Objects: " + frame->objects + "\r\n",
      frame->jpeg.data(), frame->jpeg.size());
}
