cmake_minimum_required(VERSION 3.28)
project(onnxruntime NONE)

# ONNX Runtime and its benchmark, onnxruntime_perf_test, cross-built from the source. Debian 13 has
# the library (1.21) but not the benchmark, which is only built together with the library.
#
#   llm630 cmake -G Ninja -S rootfs/onnxruntime -B build/onnxruntime
#   llm630 cmake --build build/onnxruntime       # the first time takes long
#   llm630 cmake --install build/onnxruntime --prefix DIR    # DIR/usr/local/{lib,bin}
#
# The build also puts the headers of the library in build/onnxruntime/include, for
# apps/onnxruntime_benchmark. They are not installed.
set(ORT_VERSION 1.32.0)
set(ORT_SHA256 8bb6dde72d89509b8c014a440bf113505d86af99e8f143da3de1a3feb8132561)
# A compiler can take more than 1 GB.
set(ORT_JOBS 6 CACHE STRING "Compilers at the same time")

set(STAGE ${CMAKE_BINARY_DIR}/stage/usr/local)
set(LIBRARY libonnxruntime.so.${ORT_VERSION})
include(ExternalProject)
# Without RPATH: it would be a directory of this computer. The board finds the library in
# /usr/local/lib.
# -mtune instead of the toolchain's -mcpu=cortex-a53: ONNX Runtime compiles some files with -march
# for newer processors and chooses between them when it runs. GCC warns when -mcpu and -march
# differ, and ONNX Runtime makes warnings errors.
ExternalProject_Add(ort
  URL https://github.com/microsoft/onnxruntime/archive/refs/tags/v${ORT_VERSION}.tar.gz
  URL_HASH SHA256=${ORT_SHA256}
  DOWNLOAD_NAME onnxruntime-${ORT_VERSION}.tar.gz
  SOURCE_SUBDIR cmake
  CMAKE_ARGS
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_SKIP_RPATH=ON
    -DCMAKE_CXX_FLAGS=-mtune=cortex-a53
    -Donnxruntime_BUILD_SHARED_LIB=ON
    -Donnxruntime_BUILD_UNIT_TESTS=ON   # the target onnxruntime_perf_test is defined with them
  BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel ${ORT_JOBS}
                --target onnxruntime onnxruntime_perf_test
  INSTALL_COMMAND ${CMAKE_COMMAND} -E make_directory ${STAGE}/lib ${STAGE}/bin
  COMMAND aarch64-linux-gnu-strip -o ${STAGE}/lib/${LIBRARY} <BINARY_DIR>/${LIBRARY}
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${LIBRARY} ${STAGE}/lib/libonnxruntime.so.1
  COMMAND aarch64-linux-gnu-strip -o ${STAGE}/bin/onnxruntime_perf_test
          <BINARY_DIR>/onnxruntime_perf_test
  COMMAND ${CMAKE_COMMAND} -E copy_directory <SOURCE_DIR>/include/onnxruntime/core/session
          ${CMAKE_BINARY_DIR}/include
  USES_TERMINAL_BUILD ON)

install(DIRECTORY ${CMAKE_BINARY_DIR}/stage/ DESTINATION . USE_SOURCE_PERMISSIONS)
