# Build and run an app

You build an app on the computer, send it to the board over USB (adb) and run it there. The compiler and the board's libraries are in a container, so the computer needs only Docker and adb.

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
  OUT -- "deploy: sends only the changed files with adb" --> W
  W -- "run: runs the app and opens its port to the computer" --> PC
```

## Preparation

- [Build and install](../setup/getting_started.md) is done, and the board runs Debian and is connected by USB.
- You have run `kernel/6.18/build.sh`. Apps use the headers and libraries of the SDK that it extracts. `kernel/6.18/build.sh sdk` extracts only the SDK.

## The llm630 command

```bash
source apps/llm630.sh                                      # once per shell; works in bash and zsh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # build only
llm630 cmake --build build/camera_detect --target deploy  # send what changed to /home/debian/work/camera_detect
llm630 cmake --build build/camera_detect --target run     # deploy, then run; Ctrl-C ends it
llm630 ctest --test-dir build/camera_detect               # all tests; -LE board: only those that do not use the board
```

`llm630` runs the command that follows it in the container.

- It works in every directory of the repository.
- It sets the CMake toolchain file automatically.
- The container shares the computer's network and reaches the board through the computer's adb server.
- The first run builds the container's image, so it takes a few minutes.
- Put the `source` line with the full path in `~/.bashrc` to always have it. In a script, you can write `apps/llm630.sh cmake ...`.

## Targets and options

| Target | What it does |
|---|---|
| (none) | Builds |
| `deploy` | Builds, then sends the files named by `install` to `/home/debian/work/PROJECT/`. It sends only the files whose size or time changed |
| `run` | After `deploy`, runs the app on the board. If the app uses a port, it opens it on the computer's port with the same number |

The first `cmake` takes these options.

| Option | Meaning |
|---|---|
| `-DMODEL=FILE` | Uses a model of the computer instead of the stock one. If there is a `FILE.names` (the names of the classes), it is sent, too |
| `-DRUN_COMMAND='COMMAND'` | Changes the command that `run` runs. `@MODEL@` is replaced with the model's name |

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect \
    -DMODEL=models/out/yolo26n-480-npu2.axmodel \
    -DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'
```

Without `-DMODEL`, `deploy` copies the model of the stock system to the app's directory, on the board itself.

## Tests

`ctest` runs two kinds of tests.

| Kind | Where it runs | What it checks |
|---|---|---|
| `usage` | The computer (QEMU) | The program starts with the SDK's libraries and prints the description of its arguments |
| Label `board` | The board | After `deploy`, it runs a command on the board and checks the exit code and the output |

```bash
llm630 ctest --test-dir build/camera_detect -LE board   # only those that run without the board
llm630 ctest --test-dir build/camera_detect             # all
```

## Make a new app

An app is in `apps/NAME/`, with a `CMakeLists.txt` and `src/`. The quickest way is to copy the `CMakeLists.txt` of an existing app and change it. This is the smallest example.

```
apps/hello/
├── CMakeLists.txt
└── src/
    └── main.cc
```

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

# what deploy sends to the board
install(TARGETS hello DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./hello")
```

```bash
llm630 cmake -G Ninja -S apps/hello -B build/hello
llm630 cmake --build build/hello --target run
```

### CMake parts

| Function | File | Purpose |
|---|---|---|
| `target_link_axera(TARGET LIBRARY...)` | `cmake/axera-sdk.cmake` | Links libraries of Axera's SDK. Write the names without `ax_` (`sys`, `engine`, `ivps`, `venc` and so on) |
| `llm630_add_board_targets(RUN "COMMAND" [STOCK_MODEL PATH] [PORT NUMBER])` | `cmake/llm630-board.cmake` | Makes `deploy` and `run`. `STOCK_MODEL` is a model in `/opt/m5stack/data` of the stock system. `PORT` is the port that is opened to the computer while the app runs |
| `llm630_add_usage_test()` | Same as above | A test on the computer: the program prints `usage: ` when it starts without arguments |
| `llm630_add_board_test(NAME "COMMAND" "PATTERN")` | Same as above | A test that runs a command on the board: the command succeeds and its output matches the pattern |

For an app that uses the SDK, [the CMakeLists.txt of camera_detect](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/apps/camera_detect/CMakeLists.txt) is the example to follow.

### Coding style

- C uses `.c` and `.h`, C++ uses `.cc` and `.h`.
- Google style (`clang-format -style=google`).
- `cpplint` must report 0 errors with this filter.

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

Of OpenCV, only `core` and `imgproc` are installed. To use another module, such as `imgcodecs`, add packages in two places.

- To build: `libopencv-imgcodecs-dev:arm64` in `rootfs/Dockerfile`
- For the board: `libopencv-imgcodecs410` in `rootfs/packages`

On an installed board, use `sudo apt install`.

## Rules on the board

- **Only one program can use the camera and the NPU at a time.** Stop the previous app before you start the next one.
- Users in the group `axera` can use the camera, the NPU and the encoder without being root. `debian` is in this group.
- The SDK's libraries are in `/opt/axera/lib`. Those in `/opt/lib` of the stock system are an older version and must not be mixed with them.

### See the logs

The messages of Axera's libraries go to the journal.

```bash
journalctl _COMM=camera_detect            # filter by the program's name
cat /proc/ax_proc/logctl                  # how much is logged now
echo ulog console > /proc/ax_proc/logctl  # show the libraries' messages in the terminal
echo klog all 3 > /proc/ax_proc/logctl    # leave only errors of the drivers
```
