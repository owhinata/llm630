cmake_minimum_required(VERSION 3.16)
project(camera_detect CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The user interface of the NPU driver; kernel/6.18/build.sh prepare puts it there.
set(NPU_UAPI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../kernel/work/linux-6.18/drivers/misc/onekvm_osdrv/include/uapi
    CACHE PATH "Directory that contains onekvm/ax630c_npu.h")
set(NPU_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../npu_llm/src)

find_package(Threads REQUIRED)
add_executable(camera_detect src/main.cc src/camera.cc src/isp.cc src/yolo.cc
               ${NPU_DIR}/open_npu.cc)
target_include_directories(camera_detect PRIVATE ${NPU_DIR} ${NPU_UAPI_DIR})
target_compile_options(camera_detect PRIVATE -Wall -Wextra)
target_link_libraries(camera_detect PRIVATE Threads::Threads)
