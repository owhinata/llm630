# Targets and tests that use the board, which is connected with USB:
#   deploy  copies what "install" installs to /home/debian/work/<project>, if it changed
#   run     deploys, then runs the app until it ends or Ctrl-C
set(_LLM630_BOARD_SH ${CMAKE_CURRENT_LIST_DIR}/llm630-board.sh)
enable_testing()

# llm630_add_board_targets(
#   RUN "COMMAND"        # in the app's directory; can be changed with -DRUN_COMMAND=...
#   [STOCK_MODEL PATH]   # in the stock system's /opt/m5stack/data; -DMODEL=... for one of this computer
#   [PORT NUMBER])       # of the board, to be opened on this computer while the app runs
# In commands, @MODEL@ is the name of the model.
function(llm630_add_board_targets)
  cmake_parse_arguments(ARG "" "RUN;STOCK_MODEL;PORT" "" ${ARGN})
  set(MODEL "" CACHE PATH "Model on this computer, instead of the stock one")
  set(RUN_COMMAND "${ARG_RUN}" CACHE STRING "What the target run runs on the board")
  if(MODEL)
    get_filename_component(name "${MODEL}" NAME)
  else()
    get_filename_component(name "${ARG_STOCK_MODEL}" NAME)
  endif()
  set(LLM630_MODEL_NAME "${name}" PARENT_SCOPE)
  string(REPLACE "@MODEL@" "${name}" command "${RUN_COMMAND}")

  set(dir /home/debian/work/${PROJECT_NAME})
  set(files ${PROJECT_BINARY_DIR}/board)
  add_custom_target(deploy
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${files}
    COMMAND ${CMAKE_COMMAND} --install ${PROJECT_BINARY_DIR} --prefix ${files}
    COMMAND ${_LLM630_BOARD_SH} deploy ${files} ${dir} "${MODEL}" "${ARG_STOCK_MODEL}"
    DEPENDS ${PROJECT_NAME} USES_TERMINAL VERBATIM
    COMMENT "Copying to ${dir} on the board")
  add_custom_target(run
    COMMAND ${_LLM630_BOARD_SH} run ${dir} "${command}" "${ARG_PORT}"
    DEPENDS deploy USES_TERMINAL VERBATIM
    COMMENT "Running on the board: ${command}")

  # The tests on the board need the current files there.
  add_test(NAME deploy COMMAND ${CMAKE_COMMAND} --build ${PROJECT_BINARY_DIR} --target deploy)
  set_tests_properties(deploy PROPERTIES FIXTURES_SETUP board LABELS board RESOURCE_LOCK board)
endfunction()

# llm630_add_usage_test(): on the computer, in QEMU: the program starts with the SDK's
# libraries and explains its arguments.
function(llm630_add_usage_test)
  add_test(NAME usage COMMAND ${PROJECT_NAME})
  set_tests_properties(usage PROPERTIES PASS_REGULAR_EXPRESSION "usage: "
                       ENVIRONMENT "LD_LIBRARY_PATH=${AX_SDK_DIR}/lib")
endfunction()

# llm630_add_board_test(NAME "COMMAND" "PATTERN"): runs COMMAND on the board; it must succeed
# and its output must match PATTERN. After llm630_add_board_targets.
function(llm630_add_board_test name command pattern)
  string(REPLACE "@MODEL@" "${LLM630_MODEL_NAME}" command "${command}")
  # PASS_REGULAR_EXPRESSION would ignore the exit status.
  add_test(NAME ${name} COMMAND ${_LLM630_BOARD_SH} test
           /home/debian/work/${PROJECT_NAME} "${command}" "${pattern}")
  set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED board LABELS board
                       RESOURCE_LOCK board TIMEOUT 120)
endfunction()
