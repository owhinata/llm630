cmake_minimum_required(VERSION 3.16)
project(webrtc_detect CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(TOP ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(CAMERA_DETECT ${TOP}/apps/camera_detect/src)
include(${TOP}/cmake/axera-sdk.cmake)
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0 gstreamer-sdp-1.0
                  gstreamer-video-1.0 gstreamer-webrtc-1.0)
pkg_check_modules(SOUP REQUIRED IMPORTED_TARGET libsoup-3.0)

# libaxbuffer.so, to link to. The board has its own, which our GStreamer elements use, too.
add_subdirectory(${TOP}/rootfs/gst_axera gst_axera EXCLUDE_FROM_ALL)

add_executable(webrtc_detect src/main.cc src/draw.cc src/faces.cc src/pipeline.cc
               src/tracker.cc src/viewers.cc ${CAMERA_DETECT}/yolo.cc)
target_compile_options(webrtc_detect PRIVATE -Wall -Wextra)
target_link_axera(webrtc_detect engine ivps sys)
target_link_libraries(webrtc_detect PRIVATE axbuffer ${OpenCV_LIBS} PkgConfig::GST PkgConfig::SOUP)

# What the target deploy copies to the board
install(TARGETS webrtc_detect DESTINATION .)
install(FILES web/index.html DESTINATION .)

# YOLO26n from models/build.sh if it is there, otherwise the stock system's YOLO11n
set(YOLO26 ${TOP}/models/out/yolo26n-480-npu2.axmodel)
if(EXISTS ${YOLO26})
  get_filename_component(YOLO26 ${YOLO26} ABSOLUTE)
  set(MODEL ${YOLO26} CACHE PATH "Model on this computer, instead of the stock one")
endif()
include(${TOP}/cmake/llm630-board.cmake)
llm630_add_board_targets(
  RUN "./webrtc_detect @MODEL@"
  STOCK_MODEL yolo11n/yolo11n.axmodel
  PORT 8080)
llm630_add_usage_test()
llm630_add_board_test(webrtc_detect "./webrtc_detect --frames 60 @MODEL@"
  "^60 pictures, .* 0 skipped")
