# Cross compiler for the board (Ubuntu 22.04, arm64); kernel/build.sh downloads it.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(_TC ${CMAKE_CURRENT_LIST_DIR}/../kernel/work/toolchain/bin/aarch64-none-linux-gnu-)
set(CMAKE_C_COMPILER ${_TC}gcc)
set(CMAKE_CXX_COMPILER ${_TC}g++)
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a53")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++ -static-libgcc")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
