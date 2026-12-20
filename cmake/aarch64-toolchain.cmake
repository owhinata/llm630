# Cross compiler for the board's Debian 13, in the container of apps/llm630.sh
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a53")
# FindOpenCV.cmake
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_LIST_DIR})
# ctest runs the programs of add_test() in it, on the computer.
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-aarch64-static)
