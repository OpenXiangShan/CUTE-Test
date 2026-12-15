cmake_minimum_required(VERSION 3.27)

if(NOT IS_ABSOLUTE "${TEST_BINARY_DIR}")
  message(FATAL_ERROR "TEST_BINARY_DIR must be absolute.")
endif()
file(MAKE_DIRECTORY "${TEST_BINARY_DIR}")
set(simulator "${TEST_BINARY_DIR}/simv")
file(WRITE "${simulator}" [=[#!/bin/sh
cat "${1#+CUTE_CASE=}"
]=])
file(CHMOD "${simulator}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

set(success "smoke: accepted 1 operations in 10 cycles\n")
file(WRITE "${TEST_BINARY_DIR}/pass.json" "${success}")
# Some VCS releases exit successfully after $fatal, even if a result was logged.
file(WRITE "${TEST_BINARY_DIR}/fatal.json" "${success}Fatal: simulated assertion\n")
file(WRITE "${TEST_BINARY_DIR}/no_result.json" "Simulation completed without a result\n")

foreach(case IN ITEMS pass fatal no_result)
  execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DSIMULATOR=${simulator}" "-DCASE_FILE=${TEST_BINARY_DIR}/${case}.json"
    "-DRUN_DIR=${TEST_BINARY_DIR}/${case}" -P "${CMAKE_CURRENT_LIST_DIR}/../../cmake/run_vcs_case.cmake"
    RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
  if(case STREQUAL "pass")
    if(NOT status STREQUAL "0" OR NOT diagnostic MATCHES "accepted 1 operations")
      message(FATAL_ERROR "A successful simulation was rejected:\n${diagnostic}")
    endif()
  elseif(status STREQUAL "0" OR NOT diagnostic MATCHES "VCS case did not pass \\(0\\)")
    message(FATAL_ERROR "The '${case}' simulation was not rejected:\n${diagnostic}")
  endif()
endforeach()

set(ctrl_fixture "${TEST_BINARY_DIR}/ctrl_simv")
file(WRITE "${ctrl_fixture}" [=[#!/bin/sh
test -f "${1#+CUTE_NEMU_CTRL=}" && test -f "${2#+CUTE_WORKLOAD=}" || exit 1
echo 'nemu-ctrl: ok; accepted 3 AMU ops in 20 cycles'
]=])
file(CHMOD "${ctrl_fixture}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
execute_process(COMMAND "${CMAKE_COMMAND}"
  "-DSIMULATOR=${ctrl_fixture}" "-DCTRL_LIBRARY=${TEST_BINARY_DIR}/pass.json"
  "-DWORKLOAD=${TEST_BINARY_DIR}/pass.json" "-DRUN_DIR=${TEST_BINARY_DIR}/ctrl"
  -P "${CMAKE_CURRENT_LIST_DIR}/../../cmake/run_vcs_case.cmake"
  COMMAND_ERROR_IS_FATAL ANY)
