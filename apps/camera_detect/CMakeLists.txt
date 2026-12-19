cmake_minimum_required(VERSION 3.16)
project(camera_detect CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# kernel/6.18/build.sh sdk puts it there.
set(AX_SDK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../kernel/6.18/work/axera-sdk
    CACHE PATH "Directory with include and lib of Axera's SDK")
if(NOT EXISTS ${AX_SDK_DIR}/include/ax_sys_api.h)
  message(FATAL_ERROR "No SDK in ${AX_SDK_DIR}: run kernel/6.18/build.sh sdk")
endif()

find_package(Threads REQUIRED)
add_executable(camera_detect src/main.cc src/camera.cc src/jpeg.cc src/mp4.cc
               src/sdk.cc src/video.cc src/viewer.cc src/yolo.cc)
target_include_directories(camera_detect PRIVATE ${AX_SDK_DIR}/include)
target_compile_options(camera_detect PRIVATE -Wall -Wextra)
set(AX_LIBS ax_proton ax_mipi ax_ae ax_awb ax_engine ax_ivps ax_venc ax_sys)
list(TRANSFORM AX_LIBS PREPEND ${AX_SDK_DIR}/lib/lib OUTPUT_VARIABLE AX_FILES)
list(TRANSFORM AX_FILES APPEND .so)
# The SDK's libraries find each other only through the old kind of run path.
target_link_options(camera_detect PRIVATE -Wl,--disable-new-dtags
                    -Wl,-rpath-link,${AX_SDK_DIR}/lib)
target_link_libraries(camera_detect PRIVATE ${AX_FILES} ${CMAKE_DL_LIBS}
                      Threads::Threads)
set_target_properties(camera_detect PROPERTIES
                      SKIP_BUILD_RPATH ON INSTALL_RPATH "$ORIGIN/lib")

# cmake --install makes a directory that can be copied to the board.
install(TARGETS camera_detect DESTINATION .)
install(FILES ${AX_FILES} ${AX_SDK_DIR}/lib/libax_interpreter.so
        ${AX_SDK_DIR}/lib/libsns_sc850sl.so DESTINATION lib)
