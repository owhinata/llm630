# Build and run an app

You build an app on the computer, transfer it to the board over USB (adb) and run it there. The compiler and the board's libraries are in a container, so you only need to install Docker and adb on the computer.

```mermaid
flowchart LR
  subgraph PC["Computer"]
    direction TB
    SRC["apps/NAME/<br>CMakeLists.txt, src/"]
    C["llm630 cmake<br>(cross-compiles in the container)"]
    OUT["build/NAME/"]
    SRC --> C --> OUT
  end
  subgraph BOARD["Board (Debian 13)"]
    W["/home/debian/work/NAME/"]
  end
  OUT -- "deploy: transfers only the changed files with adb" --> W
  W -- "run: runs the app and forwards the specified port to the computer" --> PC
```

## Prerequisites

- [Build and install](../setup/getting_started.md) is complete, and a board that runs Debian is connected by USB.
- You have run `kernel/7.3/build.sh`. Apps use the headers and libraries that this script extracts from the SDK to `kernel/7.3/work/axera-sdk`. To extract only the SDK's headers and libraries, run `kernel/7.3/build.sh sdk`.
- The SDK's directory is stored in the CMake cache variable `AX_SDK_DIR`. A build directory created when Linux 6.18 was the default keeps using `kernel/6.18/work/axera-sdk` until you run `llm630 cmake -U AX_SDK_DIR build/NAME`.

## The llm630 command

```bash
source apps/llm630.sh                                      # once per shell; works in bash and zsh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # build only
llm630 cmake --build build/camera_detect --target deploy  # transfer the changed files to /home/debian/work/camera_detect
llm630 cmake --build build/camera_detect --target run     # deploy, then run; Ctrl-C stops it
llm630 ctest --test-dir build/camera_detect               # all tests; add -LE board to run only the tests that do not use the board
```

`llm630` runs the command given as its arguments in the container.

- It works in any directory of the repository.
- It sets the CMake toolchain file automatically.
- The container shares the computer's network and connects to the board through the computer's adb server.
- The first run builds the container image, so it takes a few minutes.
- Put the `source` line with the full path in `~/.bashrc` to have the command in every new shell. A script can run `apps/llm630.sh cmake ...` instead.

## Targets and options

| Target | What it does |
|---|---|
| (none) | Builds |
| `deploy` | Builds, then transfers the files named by `install` to `/home/debian/work/PROJECT/`. It transfers only the files whose size or modification time changed |
| `run` | After `deploy`, runs the app on the board. If `PORT` of `llm630_add_board_targets()` sets a port, it forwards that port of the board to the same port number on the computer while the app runs (port forwarding) |

`run` forwards only the port set in `PORT` to the computer. It does not detect the ports that an app uses.

You can pass these options when you configure the build with CMake (`llm630 cmake -S ... -B ...`).

| Option | Meaning |
|---|---|
| `-DMODEL=FILE` | Uses a model on the computer instead of the app's default model. If there is a `FILE.names` (class names), it is transferred too |
| `-DRUN_COMMAND='COMMAND'` | Changes the command that `run` runs. `@MODEL@` is replaced with the model's name |

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect \
    -DMODEL=models/out/yolo26n-480-npu2.axmodel \
    -DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'
```

The model that is used without `-DMODEL` depends on the app.

- camera_detect and npu_llm use a model that is included in the stock system. `deploy` copies the model on the board, from the stock system's `/opt/m5stack/data` to the app's directory.
- webrtc_detect uses `models/out/yolo26n-480-npu2.axmodel` if this file exists on the computer. Otherwise, it uses the YOLO11n that is included in the stock system.

`MODEL` is a CMake cache variable. Once you pass `-DMODEL=...`, the setting stays even when you run `cmake` again without `-DMODEL`.

- To use the model that is included in the stock system, pass `-DMODEL=` (an empty value).
- To go back to the app's default model, pass `-UMODEL`.

`deploy` copies the stock system's model only when the app's directory has no file with the same name. Give a model that you made a name different from the stock system's models (`yolo11n.axmodel`, `qwen2.5-0.5B-prefill-20e`). If you have transferred a model with the same name, the app uses that model even when you pass `-DMODEL=`.

`RUN_COMMAND` is a cache variable, too. To go back to the default command, pass `-URUN_COMMAND`.

## Tests

`ctest` runs two kinds of tests.

| Kind | Environment | What it checks |
|---|---|---|
| `usage` | The computer (QEMU) | The program loads the SDK's libraries, starts and prints the description of its arguments |
| Label `board` | The board | After `deploy`, it runs a command on the board and checks the exit code and the output |

```bash
llm630 ctest --test-dir build/camera_detect -LE board   # only the tests that do not use the board
llm630 ctest --test-dir build/camera_detect             # all tests
```

## Create a new app

Create an app in `apps/NAME/`, with a `CMakeLists.txt` and `src/`. The easiest way is to copy the `CMakeLists.txt` of an existing app and change what you need. The following is a minimal example.

```
apps/hello/
├── CMakeLists.txt
└── src/
    └── main.cc
```

`CMakeLists.txt` contains the following.

```cmake
cmake_minimum_required(VERSION 3.16)
project(hello CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(hello src/main.cc)
target_compile_options(hello PRIVATE -Wall -Wextra)

# the files that deploy transfers to the board
install(TARGETS hello DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./hello")
```

`src/main.cc` contains the following.

```cpp
#include <cstdio>

int main() {
  std::puts("Hello, LLM630!");
  return 0;
}
```

Build the app and run it on the board with the following commands.

```bash
llm630 cmake -G Ninja -S apps/hello -B build/hello
llm630 cmake --build build/hello --target run
```

`run` runs `./hello` on the board, and the app prints the following line.

```text
Hello, LLM630!
```

This example was cross-compiled on 2026-12-22 and run in QEMU on the computer, where it printed this output. `run` on the board has not been verified with this example.

### CMake helper functions

| Function | File | Purpose |
|---|---|---|
| `target_link_axera(TARGET LIBRARY...)` | `cmake/axera-sdk.cmake` | Links libraries of Axera's SDK. Write the library names without `ax_` (`sys`, `engine`, `ivps`, `venc` and so on) |
| `llm630_add_board_targets(RUN "COMMAND" [STOCK_MODEL PATH] [PORT NUMBER])` | `cmake/llm630-board.cmake` | Defines the `deploy` and `run` targets. `STOCK_MODEL` is a model in `/opt/m5stack/data` of the stock system. `PORT` is the board's port that is forwarded to the computer while the app runs |
| `llm630_add_usage_test()` | Same as above | A test on the computer that checks that the program prints `usage: ` when it starts without arguments |
| `llm630_add_board_test(NAME "COMMAND" "PATTERN")` | Same as above | A test that runs a command on the board and checks that it succeeds and that its output matches the pattern |

When you create an app that uses the SDK, see [the CMakeLists.txt of camera_detect](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/apps/camera_detect/CMakeLists.txt) for reference.

### Coding style

- C files use `.c` and `.h`; C++ files use `.cc` and `.h`.
- Follow the Google style (`clang-format -style=google`).
- `cpplint` must report 0 errors with the following filter.

```bash
cpplint --filter=-legal/copyright,-build/include_subdir,-build/namespaces,-build/c++11,-runtime/references,-build/include_order FILE...
```

## Use OpenCV and GStreamer

```cmake
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(myapp PRIVATE ${OpenCV_LIBS} PkgConfig::GST)
```

Only the `core` and `imgproc` modules of OpenCV are installed. To use another module, such as `imgcodecs`, add packages in two places.

- For the build: `libopencv-imgcodecs-dev:arm64` in `rootfs/Dockerfile`
- For the board: `libopencv-imgcodecs410` in `rootfs/packages`

On a board that is already installed, you can add the package with `sudo apt install`.

## Runtime constraints on the board

- **Only one program can use the camera and the NPU at a time.** Stop the running app before you run the next one.
- Users in the group `axera` can use the camera, the NPU and the encoder without being root. `debian` is in this group.
- The SDK's libraries are in `/opt/axera/lib`. The libraries in `/opt/lib` of the stock system are an older version and cannot be mixed with them.

### View the logs

Axera's libraries write their messages to the systemd journal.

```bash
journalctl _COMM=camera_detect            # filter by program name
cat /proc/ax_proc/logctl                  # the current log output settings
echo ulog console > /proc/ax_proc/logctl  # print the libraries' messages to the terminal
echo klog all 3 > /proc/ax_proc/logctl    # log only errors from the drivers
```
