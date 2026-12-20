# Axera's SDK, which kernel/6.18/build.sh sdk extracts. The board has its libraries in
# /opt/axera/lib, where the dynamic linker looks.
set(AX_SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/../kernel/6.18/work/axera-sdk
    CACHE PATH "Directory with include and lib of Axera's SDK")
if(NOT EXISTS ${AX_SDK_DIR}/include/ax_sys_api.h)
  message(FATAL_ERROR "No SDK in ${AX_SDK_DIR}: run kernel/6.18/build.sh sdk")
endif()

# target_link_axera(TARGET LIBRARY...): the libraries without "ax_"
function(target_link_axera target)
  list(TRANSFORM ARGN PREPEND ${AX_SDK_DIR}/lib/libax_ OUTPUT_VARIABLE files)
  list(TRANSFORM files APPEND .so)
  target_include_directories(${target} PUBLIC ${AX_SDK_DIR}/include)
  target_link_libraries(${target} PRIVATE ${files})
  # Where the linker finds the libraries that these need.
  target_link_options(${target} PRIVATE -Wl,-rpath-link,${AX_SDK_DIR}/lib)
endfunction()
