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

# What the target deploy copies to the board
install(TARGETS npu_llm DESTINATION .)
install(PROGRAMS src/encode.py DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
set(ASK "python3 encode.py @MODEL@/qwen.tiktoken 'What is the capital of Japan?' | ./npu_llm")
llm630_add_board_targets(
  RUN "${ASK} @MODEL@"
  STOCK_MODEL qwen2.5-0.5B-prefill-20e)
llm630_add_usage_test()
llm630_add_board_test(npu_llm "${ASK} --max 32 @MODEL@" "Tokyo")
