cmake_minimum_required(VERSION 3.16)
project(gst_axera CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/axera-sdk.cmake)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-video-1.0)
set(CAMERA_DETECT ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/camera_detect/src)

# Axera's memory in GStreamer's buffers; for the plugin and for apps. The SDK's memory is made for
# the camera's pictures, so the camera is in here, too.
add_library(axbuffer SHARED src/axbuffer.cc ${CAMERA_DETECT}/camera.cc ${CAMERA_DETECT}/sdk.cc)
target_include_directories(axbuffer PUBLIC src ${CAMERA_DETECT})
target_compile_options(axbuffer PRIVATE -Wall -Wextra)
target_link_axera(axbuffer proton mipi ae awb engine ivps venc sys)
target_link_libraries(axbuffer PUBLIC PkgConfig::GST PRIVATE ${CMAKE_DL_LIBS})

add_library(gstaxera MODULE src/plugin.cc src/camerasrc.cc src/h264enc.cc)
target_compile_options(gstaxera PRIVATE -Wall -Wextra)
target_link_axera(gstaxera venc sys)
target_link_libraries(gstaxera PRIVATE axbuffer)

# Where the board's dynamic linker and GStreamer look
install(TARGETS axbuffer DESTINATION usr/local/lib)
install(TARGETS gstaxera DESTINATION usr/lib/aarch64-linux-gnu/gstreamer-1.0)
