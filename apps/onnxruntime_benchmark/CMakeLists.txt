cmake_minimum_required(VERSION 3.16)
project(onnxruntime_benchmark CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/axera-sdk.cmake)

# ONNX Runtime as rootfs/onnxruntime builds it: the headers, and for the tests the library and
# onnxruntime_perf_test. On the board both are in the root file system.
set(ORT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../build/onnxruntime
    CACHE PATH "Build directory of rootfs/onnxruntime")
if(NOT EXISTS ${ORT_DIR}/include/onnxruntime_ep_c_api.h)
  message(FATAL_ERROR "No ONNX Runtime in ${ORT_DIR}: run rootfs/build.sh, or build "
                      "rootfs/onnxruntime as its CMakeLists.txt says")
endif()

# The execution provider that runs compiled models on the NPU. ONNX Runtime loads it and gives
# it its functions, so it is not linked with ONNX Runtime.
add_library(axera_ep MODULE src/factory.cc src/ep.cc src/npu.cc)
target_include_directories(axera_ep PRIVATE ${ORT_DIR}/include)
target_compile_options(axera_ep PRIVATE -Wall -Wextra -fvisibility=hidden)
target_link_options(axera_ep PRIVATE -Wl,--no-undefined)
target_link_axera(axera_ep engine sys)
add_custom_target(onnxruntime_benchmark ALL DEPENDS axera_ep)

# The models of coral-dev's litert-benchmark as "models/build.sh benchmark" compiles them for the
# NPU: NAME.onnx, which ONNX Runtime loads, names NAME.axmodel. That needs Docker, which is
# not in the container of this build. With -DCPU=ON also the models as they are before that,
# for --device cpu.
set(MODEL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../models)
option(CPU "Also install the models for the CPU" OFF)
set(MODELS inception-v1-12 inception_v4_Opset17 mobilenet_v1_1.0_224 mobilenetv2_100_Opset17
    ssd_mobilenet_v1_12 ssd_mobilenet_v2_face_quant_postprocess)
set(MODEL_FILES)
foreach(model ${MODELS})
  set(files ${MODEL_DIR}/out/${model}-npu2.onnx ${MODEL_DIR}/out/${model}-npu2.axmodel)
  if(CPU)
    if(EXISTS ${MODEL_DIR}/dl/${model}.onnx)
      list(APPEND files ${MODEL_DIR}/dl/${model}.onnx)
    else()
      list(APPEND files ${MODEL_DIR}/out/${model}.onnx)   # made from TensorFlow Lite
    endif()
  endif()
  foreach(file ${files})
    if(EXISTS ${file})
      list(APPEND MODEL_FILES ${file})
    else()
      message(NOTICE "Without ${file}. To make it: models/build.sh benchmark, then this again.")
    endif()
  endforeach()
endforeach()

# What the target deploy copies to the board
install(TARGETS axera_ep DESTINATION .)
install(FILES ${MODEL_FILES} DESTINATION .)
install(PROGRAMS src/onnxruntime_benchmark.sh src/epcontext.py DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./onnxruntime_benchmark.sh")
llm630_add_board_test(mobilenetv2
  "./onnxruntime_benchmark.sh --runs 5 mobilenetv2_100_Opset17-npu2.onnx"
  "^mobilenetv2_100_Opset17-npu2 +[0-9.]+ +[0-9.]+ +[0-9.]+")

# What the script does with a model that is not for the device, and with a result of the
# benchmark that is not complete. test/fake_perf_test.sh stands for the benchmark.
add_test(NAME script COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/script_test.sh)

# On the computer, in QEMU, there is no NPU: test/stub_*.cc stand for Axera's libraries, and
# test/stub.onnx with stub.axmodel for a model. ep_test checks what the execution provider
# gives; the test benchmark runs onnxruntime_perf_test with it, as on the board. A model that
# is not compiled (test/plain.onnx) runs on the CPU alone, also with the execution provider:
# the test cpu shows that, and not_compiled that the script refuses it for the NPU.
set(ORT ${ORT_DIR}/stage/usr/local)
if(EXISTS ${ORT}/bin/onnxruntime_perf_test AND CMAKE_CROSSCOMPILING_EMULATOR)
  set(STUB ${CMAKE_CURRENT_BINARY_DIR}/stub)
  foreach(name engine sys)
    add_library(stub_${name} SHARED test/stub_${name}.cc)
    target_include_directories(stub_${name} PRIVATE ${AX_SDK_DIR}/include)
    set_target_properties(stub_${name} PROPERTIES OUTPUT_NAME ax_${name}
                          LIBRARY_OUTPUT_DIRECTORY ${STUB})
  endforeach()
  add_executable(ep_test test/ep_test.cc)
  target_include_directories(ep_test PRIVATE ${ORT_DIR}/include)
  target_link_libraries(ep_test PRIVATE ${ORT}/lib/libonnxruntime.so.1)
  add_dependencies(onnxruntime_benchmark stub_engine stub_sys ep_test)

  set(MODEL ${CMAKE_CURRENT_SOURCE_DIR}/test/stub.onnx)
  set(LIBRARIES "LD_LIBRARY_PATH=${STUB}:${ORT}/lib")
  add_test(NAME ep COMMAND ep_test $<TARGET_FILE:axera_ep> ${MODEL})
  set_tests_properties(ep PROPERTIES ENVIRONMENT "${LIBRARIES}"
                       PASS_REGULAR_EXPRESSION "stub engine: 3 runs.*the results are right")
  add_test(NAME benchmark COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/src/onnxruntime_benchmark.sh
           --runs 4 ${MODEL})
  set_tests_properties(benchmark PROPERTIES
    ENVIRONMENT "${LIBRARIES};EP_LIBRARY=$<TARGET_FILE:axera_ep>;PERF_TEST=${CMAKE_CROSSCOMPILING_EMULATOR} ${ORT}/bin/onnxruntime_perf_test"
    PASS_REGULAR_EXPRESSION "\nstub +[0-9.]+ +[0-9.]+ +[0-9.]+")
  set(PLAIN ${CMAKE_CURRENT_SOURCE_DIR}/test/plain.onnx)
  add_test(NAME cpu COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/src/onnxruntime_benchmark.sh
           --device cpu --runs 4 ${PLAIN})
  add_test(NAME not_compiled COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/src/onnxruntime_benchmark.sh
           --runs 4 ${PLAIN})
  get_test_property(benchmark ENVIRONMENT environment)
  set_tests_properties(cpu PROPERTIES ENVIRONMENT "${environment}"
                       PASS_REGULAR_EXPRESSION "\nplain +[0-9.]+ +[0-9.]+ +[0-9.]+")
  set_tests_properties(not_compiled PROPERTIES ENVIRONMENT "${environment}"
                       PASS_REGULAR_EXPRESSION "plain.onnx is not compiled for the NPU")
endif()
