cmake_minimum_required(VERSION 3.16)
project(npu_llm CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/axera-sdk.cmake)

add_executable(npu_llm src/main.cc src/llm.cc src/npu_model.cc)
target_compile_options(npu_llm PRIVATE -Wall -Wextra)
target_link_axera(npu_llm engine sys)

# cmake --install makes a directory that can be copied to the board.
install(TARGETS npu_llm DESTINATION .)
install(PROGRAMS src/encode.py DESTINATION .)
