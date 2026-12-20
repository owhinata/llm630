// Finds objects in the camera's picture, draws them into it and shows the video
// in web browsers with WebRTC.
#include <glib-unix.h>
#include <gst/gst.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#include "pipeline.h"
#include "viewers.h"

namespace {

struct Options {
  PipelineOptions pipeline;
  std::string address = "127.0.0.1";
  int port = 8080;
};

[[noreturn]] void Usage(const char* name) {
  fprintf(stderr,
          "usage: %s [options] MODEL.axmodel\n"
          "  --port N         web page (default 8080)\n"
          "  --address A      let other computers open it at this address of "
          "the board\n                   (0.0.0.0: all); there is no password\n"
          "  --size WxH       of the video: 1280x720 (default) or 1920x1080\n"
          "  --bitrate N      of the video in kbit/s (default 4000)\n"
          "  --threshold T    lowest score, 0 to 1 (default 0.45, with "
          "faces 0.25)\n"
          "  --faces          put a cartoon face over each object; the default "
          "if\n                   the model finds only heads\n"
          "  --boxes          draw boxes with names instead\n"
          "  --frames N       stop after N pictures\n"
          "  --print          print the objects of each picture: name, score "
          "and\n                   [left top right bottom] as shares of the "
          "picture\n",
          name);
  exit(2);
}

Options Parse(int argc, char** argv) {
  Options o;
  PipelineOptions& p = o.pipeline;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--print") {
      p.print = true;
      continue;
    }
    if (arg == "--faces" || arg == "--boxes") {
      p.drawing = arg == "--faces" ? Drawing::kFaces : Drawing::kBoxes;
      continue;
    }
    if (arg[0] != '-' && p.model.empty()) {
      p.model = arg;
      continue;
    }
    if (i + 1 == argc) Usage(argv[0]);
    const std::string value = argv[++i];
    if (arg == "--port") {
      o.port = atoi(value.c_str());
    } else if (arg == "--address") {
      o.address = value;
    } else if (arg == "--size" && value == "1280x720") {
      p.width = 1280, p.height = 720;
    } else if (arg == "--size" && value == "1920x1080") {
      p.width = 1920, p.height = 1080;
    } else if (arg == "--bitrate") {
      p.bitrate = atoi(value.c_str());
    } else if (arg == "--threshold") {
      p.threshold = atof(value.c_str());
    } else if (arg == "--frames") {
      p.pictures = atoll(value.c_str());
    } else {
      Usage(argv[0]);
    }
  }
  if (p.model.empty() || o.port < 1 || o.port > 65535 || p.bitrate < 64 ||
      p.bitrate > 100000 || !p.pictures ||
      !(p.threshold >= 0 && p.threshold < 1))
    Usage(argv[0]);
  return o;
}

gboolean Quit(gpointer loop) {
  g_main_loop_quit(static_cast<GMainLoop*>(loop));
  return G_SOURCE_CONTINUE;
}

// The page is next to the program.
std::string PagePath() {
  gchar* program = g_file_read_link("/proc/self/exe", nullptr);
  gchar* directory = g_path_get_dirname(program ? program : ".");
  const std::string path = std::string(directory) + "/index.html";
  g_free(directory);
  g_free(program);
  return path;
}

void Run(const Options& options) {
  GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
  g_unix_signal_add(SIGINT, Quit, loop);
  g_unix_signal_add(SIGTERM, Quit, loop);
  Pipeline pipeline(options.pipeline);
  {
    const Viewers viewers(&pipeline, options.pipeline.bitrate, PagePath(),
                          options.address, options.port);
    fprintf(stderr, "showing the video on http://%s:%d/\n",
            options.address.c_str(), options.port);
    pipeline.Start(loop);
    g_main_loop_run(loop);
  }
  g_main_loop_unref(loop);
  pipeline.Finish();
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = Parse(argc, argv);
  gst_init(nullptr, nullptr);
  try {
    Run(options);
  } catch (const std::exception& e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
  }
  return 0;
}
