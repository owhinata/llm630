cmake_minimum_required(VERSION 3.16)
project(npu_llm CXX)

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

add_executable(npu_llm src/main.cc src/llm.cc src/npu_model.cc)
target_include_directories(npu_llm PRIVATE ${AX_SDK_DIR}/include)
target_compile_options(npu_llm PRIVATE -Wall -Wextra)
set(AX_LIBS ax_engine ax_sys)
list(TRANSFORM AX_LIBS PREPEND ${AX_SDK_DIR}/lib/lib OUTPUT_VARIABLE AX_FILES)
list(TRANSFORM AX_FILES APPEND .so)
# The SDK's libraries find each other only through the old kind of run path.
target_link_options(npu_llm PRIVATE -Wl,--disable-new-dtags
                    -Wl,-rpath-link,${AX_SDK_DIR}/lib)
target_link_libraries(npu_llm PRIVATE ${AX_FILES})
set_target_properties(npu_llm PROPERTIES
                      SKIP_BUILD_RPATH ON INSTALL_RPATH "$ORIGIN/lib")

# cmake --install makes a directory that can be copied to the board.
install(TARGETS npu_llm DESTINATION .)
install(PROGRAMS src/encode.py DESTINATION .)
install(FILES ${AX_FILES} ${AX_SDK_DIR}/lib/libax_interpreter.so
        DESTINATION lib)
