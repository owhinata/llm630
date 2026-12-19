cmake_minimum_required(VERSION 3.16)
project(npu_llm CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The user interface of the NPU driver; kernel/6.18/build.sh prepare puts it there.
set(NPU_UAPI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../kernel/work/linux-6.18/drivers/misc/onekvm_osdrv/include/uapi
    CACHE PATH "Directory that contains onekvm/ax630c_npu.h")

add_executable(npu_llm src/main.cc src/llm.cc src/open_npu.cc)
target_include_directories(npu_llm PRIVATE ${NPU_UAPI_DIR})
target_compile_options(npu_llm PRIVATE -Wall -Wextra)
