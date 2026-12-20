cmake_minimum_required(VERSION 3.16)
project(camera_detect CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/axera-sdk.cmake)

find_package(Threads REQUIRED)
add_executable(camera_detect src/main.cc src/camera.cc src/jpeg.cc src/mp4.cc
               src/sdk.cc src/video.cc src/viewer.cc src/yolo.cc)
target_compile_options(camera_detect PRIVATE -Wall -Wextra)
target_link_axera(camera_detect proton mipi ae awb engine ivps venc sys)
target_link_libraries(camera_detect PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)

# What the target deploy copies to the board
install(TARGETS camera_detect DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(
  RUN "./camera_detect --port 8080 @MODEL@"
  STOCK_MODEL yolo11n/yolo11n.axmodel
  PORT 8080)
llm630_add_usage_test()
llm630_add_board_test(camera_detect "./camera_detect --frames 60 @MODEL@"
  "^60 frames, .* 0 skipped")
