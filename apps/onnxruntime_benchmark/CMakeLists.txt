cmake_minimum_required(VERSION 3.16)
project(onnxruntime_benchmark NONE)

# The models of coral-dev's litert-benchmark that the ONNX Model Zoo has, as they are before a
# conversion to axmodel: repository at https://huggingface.co/onnxmodelzoo, its revision, SHA-256
# of <repository>.onnx. The zoo has no MobileNet v1 and no SSD MobileNet v2 for faces.
set(MODELS
  inception-v1-12 81b6d1904d509a0940c8fccfdcbcbb350e0d61cc
  814b31a6316873bd03d2d808415ce1f40a7bf48ad88eab5ecc3cdc8dc6cf38ec
  inception_v4_Opset17 66ecb8d0855eed066d340d8ea69a74e12b5106f2
  b693399339ff86272b78bc5917c191727bb7f569513149c4a11c3acf208befe9
  mobilenetv2_100_Opset17 7fd7ba96344f2cfc57ce64083c5029f44b9fc83f
  fbfdd0ff7c3404264a44644a8d134e5a488e97a926beffb64c774cc534f90681
  ssd_mobilenet_v1_12 019281f3fcb151a90e491f3b2f0273f9f31bd6be
  b8fba5e404077d4048d27fcd1667e85e27e192eb9bf51e696c46a3acd7d21058)
set(MODEL_DIR ${CMAKE_CURRENT_BINARY_DIR}/models)
set(MODEL_FILES)
while(MODELS)
  list(POP_FRONT MODELS name revision hash)
  set(file ${MODEL_DIR}/${name}.onnx)
  if(NOT EXISTS ${file})
    message(STATUS "Downloading ${name}.onnx")
    file(DOWNLOAD https://huggingface.co/onnxmodelzoo/${name}/resolve/${revision}/${name}.onnx
         ${file}.part EXPECTED_HASH SHA256=${hash})
    file(RENAME ${file}.part ${file})
  endif()
  list(APPEND MODEL_FILES ${file})
endwhile()

# Nothing to build here: onnxruntime_perf_test is in the root file system (rootfs/onnxruntime).
add_custom_target(onnxruntime_benchmark ALL)

# What the target deploy copies to the board
install(FILES ${MODEL_FILES} DESTINATION .)
install(PROGRAMS src/onnxruntime_benchmark.sh DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./onnxruntime_benchmark.sh")
llm630_add_board_test(mobilenetv2 "./onnxruntime_benchmark.sh --runs 5 mobilenetv2_100_Opset17.onnx"
  "^mobilenetv2_100_Opset17 +[0-9.]+ +[0-9.]+ +[0-9.]+")

# On the computer, in QEMU: the benchmark of build/onnxruntime runs the smallest model.
set(ORT ${CMAKE_CURRENT_SOURCE_DIR}/../../build/onnxruntime/stage/usr/local)
if(EXISTS ${ORT}/bin/onnxruntime_perf_test AND CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME qemu COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/src/onnxruntime_benchmark.sh
           --threads 1 --runs 1 ${MODEL_DIR}/mobilenetv2_100_Opset17.onnx)
  set_tests_properties(qemu PROPERTIES ENVIRONMENT
    "PERF_TEST=${CMAKE_CROSSCOMPILING_EMULATOR} ${ORT}/bin/onnxruntime_perf_test;LD_LIBRARY_PATH=${ORT}/lib")
endif()
