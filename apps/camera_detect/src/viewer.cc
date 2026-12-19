#include "viewer.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "mp4.h"

namespace {

constexpr size_t kMaxClients = 8;
constexpr size_t kMaxRequest = 8192;
// A browser that is further behind continues with the next key picture.
constexpr size_t kMaxParts = 60;

constexpr char kPage[] = R"(<!DOCTYPE html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>camera_detect</title>
<style>
body { margin: 0; background: #111; color: #ddd; font: 16px sans-serif; }
div { position: relative; margin: auto; aspect-ratio: 16 / 9;
      max-width: calc((100vh - 3.5em) * 16 / 9); }
video, canvas { position: absolute; width: 100%; height: 100%; }
p { margin: 0; padding: .8em; text-align: center; }
</style>
<div>
<video id="video" muted autoplay playsinline></video>
<canvas id="boxes" width="1280" height="720"></canvas>
</div>
<p id="status">Waiting for the camera</p>
<script>
const video = document.getElementById('video');
const canvas = document.getElementById('boxes');
const status = document.getElementById('status');
const context = canvas.getContext('2d');
const sleep = ms => new Promise(done => setTimeout(done, ms));
let pending = [];  // objects of pictures that are not shown yet
let shown = [];    // when the last pictures were shown
let stopPlaying = () => {};

function draw(objects) {
  context.clearRect(0, 0, canvas.width, canvas.height);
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

// Runs for every picture that the browser shows.
function onPicture(now, info) {
  let objects = null;
  while (pending.length && pending[0].time <= info.mediaTime + .002)
    objects = pending.shift().objects;
  if (objects) {
    draw(objects);
    shown.push(now);
    shown = shown.filter(t => now - t <= 2000);
    const seconds = (now - shown[0]) / 1000;
    const rate = seconds ? ((shown.length - 1) / seconds).toFixed(0) : '-';
    status.textContent = `${rate} pictures per second, ` +
        `${objects.length} object${objects.length == 1 ? '' : 's'}`;
  }
  video.requestVideoFrameCallback(onPicture);
}

// Cuts the endless reply into its parts.
async function* parts(body) {
  const reader = body.getReader();
  let data = new Uint8Array(0);
  async function take(size) {
    while (data.length < size) {
      const {value, done} = await reader.read();
      if (done) throw new Error('end');
      const more = new Uint8Array(data.length + value.length);
      more.set(data);
      more.set(value, data.length);
      data = more;
    }
    const result = data.slice(0, size);
    data = data.subarray(size);
    return result;
  }
  for (;;) {
    const sizes = new DataView((await take(8)).buffer);
    const text = new TextDecoder().decode(await take(sizes.getUint32(0)));
    yield [JSON.parse(text), await take(sizes.getUint32(4))];
  }
}

// Shows the newest pictures: a live picture must not fall behind.
function follow() {
  const ranges = video.buffered;
  if (!ranges.length) return;
  const start = ranges.start(ranges.length - 1);
  const end = ranges.end(ranges.length - 1);
  const behind = end - video.currentTime;
  if (video.currentTime < start || behind > 1 || behind < -.1)
    video.currentTime = Math.max(start, end - .1);
  video.playbackRate = behind > .2 ? 1.1 : 1;
  if (video.paused) video.play().catch(() => {});
}

async function play() {
  const abort = new AbortController();
  const source = new MediaSource();
  const url = URL.createObjectURL(source);
  stopPlaying = () => abort.abort();
  try {
    const opened = new Promise(done => source.onsourceopen = done);
    video.src = url;
    await opened;
    const reply = await fetch('/video', {signal: abort.signal});
    if (!reply.ok) throw new Error(reply.status);
    let buffer = null;
    const change = async action => {
      const done = new Promise((yes, no) => {
        buffer.onupdateend = yes;
        buffer.onerror = no;
      });
      action();
      await done;
    };
    for await (const [about, data] of parts(reply.body)) {
      if (about.codec) {
        const type = `video/mp4; codecs="${about.codec}"`;
        if (buffer) buffer.changeType(type);
        else buffer = source.addSourceBuffer(type);
      } else {
        pending.push(about);
      }
      await change(() => buffer.appendBuffer(data));
      follow();
      const old = video.currentTime - 20;
      if (video.buffered.length && video.buffered.start(0) < old - 10)
        await change(() => buffer.remove(0, old));
    }
  } finally {
    abort.abort();
    URL.revokeObjectURL(url);
    pending = [];
    shown = [];
    draw([]);
  }
}

async function run() {
  video.requestVideoFrameCallback(onPicture);
  for (;;) {
    while (document.hidden) await sleep(200);
    try {
      await play();
    } catch (error) {
      if (document.hidden) continue;
      status.textContent = error.name == 'NotSupportedError' ?
          'This browser cannot play H.264' : 'No connection to the board';
      await sleep(1000);
    }
  }
}
document.onvisibilitychange = () => { if (document.hidden) stopPlaying(); };
run();
</script>
)";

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

std::string Part(const std::string& description, const std::string& data) {
  std::string out;
  for (const size_t size : {description.size(), data.size()})
    for (int shift = 24; shift >= 0; shift -= 8)
      out += static_cast<char>(size >> shift & 0xff);
  return out + description + data;
}

}  // namespace

Viewer::Viewer(const std::string& address, int port, int width, int height)
    : width_(width), height_(height) {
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

void Viewer::Show(const uint8_t* data, size_t size, uint64_t time,
                  const std::vector<Detection>& found) {
  const H264Picture picture(data, size);
  if (picture.slices.empty()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!picture.sps.empty() && !picture.pps.empty())
    header_ = std::make_shared<std::string>(
        Part("{\"codec\":\"" + CodecName(picture.sps) + "\"}",
             Mp4Header(picture.sps, picture.pps, width_, height_)));
  if (!header_) return;

  // How long a picture lasts is known only when the next one comes, so use the
  // time since the one before. The browser gets a video without gaps.
  const uint64_t passed = std::clamp<uint64_t>(time - last_time_, 5000, 100000);
  last_time_ = time;
  const uint32_t duration = passed * kMp4TicksPerSecond / 1000000;
  char text[160];
  snprintf(text, sizeof(text), "{\"time\":%.5f,\"objects\":[",
           static_cast<double>(next_tick_) / kMp4TicksPerSecond);
  std::string about = text;
  for (const Detection& d : found) {
    snprintf(text, sizeof(text),
             "%s{\"name\":\"%s\",\"score\":%.2f,\"box\":[%.4f,%.4f,%.4f,%.4f]}",
             &d == &found[0] ? "" : ",", LabelName(d.label), d.score, d.left,
             d.top, d.right, d.bottom);
    about += text;
  }
  const auto part = std::make_shared<const std::string>(
      Part(about + "]}", Mp4Fragment(++count_, next_tick_, duration, picture)));
  next_tick_ += duration;

  for (const auto& c : clients_) {
    if (!c->watching) continue;
    if (c->parts.size() >= kMaxParts) {
      c->parts.clear();
      c->waits_for_key = true;
    }
    if (c->waits_for_key) {
      if (!picture.key) {
        need_key_ = true;
        continue;
      }
      c->waits_for_key = false;
      c->parts.push_back(header_);
    }
    c->parts.push_back(part);
  }
  changed_.notify_all();
}

void Viewer::Accept() {
  while (!stop_) {
    pollfd p = {listener_, POLLIN, 0};
    const bool ready = poll(&p, 1, 200) > 0;
    std::lock_guard<std::mutex> lock(mutex_);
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
      Serve(c);
      shutdown(c->socket, SHUT_RDWR);
      c->done = true;
    });
    clients_.push_back(std::move(client));
  }
}

void Viewer::Serve(Client* client) {
  const int socket = client->socket;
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

    if (line.compare(0, 11, "GET /video ") == 0) {
      SendVideo(client);
      return;
    }
    if (line.compare(0, 6, "GET / ") == 0) {
      if (!Reply(socket, "200 OK", "Content-Type: text/html\r\n", kPage,
                 sizeof(kPage) - 1))
        return;
    } else {
      // The request may have a body, which is not read, so close.
      Reply(socket, "404 Not Found", "Connection: close\r\n", "", 0);
      return;
    }
  }
}

void Viewer::SendVideo(Client* client) {
  const std::string head =
      "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
      "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
  if (!SendAll(client->socket, head.data(), head.size())) return;
  std::unique_lock<std::mutex> lock(mutex_);
  client->watching = true;
  need_key_ = true;
  ++watchers_;
  while (true) {
    changed_.wait(lock, [&] { return stop_ || !client->parts.empty(); });
    if (stop_) break;
    const auto part = client->parts.front();
    client->parts.pop_front();
    lock.unlock();
    const bool sent = SendAll(client->socket, part->data(), part->size());
    lock.lock();
    if (!sent) break;
  }
  --watchers_;
  client->watching = false;
}
