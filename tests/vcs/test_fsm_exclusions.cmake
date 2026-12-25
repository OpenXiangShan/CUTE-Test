cmake_minimum_required(VERSION 3.27)

# Exercise the merge without VCS or a particular CUTE checkout.
if(NOT IS_ABSOLUTE "${TEST_BINARY_DIR}")
  message(FATAL_ERROR "TEST_BINARY_DIR must be absolute.")
endif()
set(dir "${TEST_BINARY_DIR}")
file(MAKE_DIRECTORY "${dir}/runs/case/test.vdb")
file(WRITE "${dir}/cute_coverage.hier" "")
file(WRITE "${dir}/urg" [=[#!/bin/sh
rules=
while [ "$1" != -report ]; do
  [ "$#" -gt 0 ] || exit 1
  if [ "$1" = -elfile ]; then rules=$2; fi
  shift
done
mkdir -p "$2"
echo "$rules" > "$2/dashboard.html"
]=])
file(CHMOD "${dir}/urg" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

function(merge enabled expected)
  execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DSIM_DIR=${dir}" "-DURG=${dir}/urg" "-DPOLICY_DIR=${dir}" "-DRTL_DIR=${dir}"
    "-DFSM_EXCLUSIONS=${enabled}" -P "${CMAKE_CURRENT_LIST_DIR}/../../cmake/merge_vcs_coverage.cmake"
    RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
  if(expected STREQUAL "reject")
    if(status STREQUAL "0" OR NOT diagnostic MATCHES "FSM checksum")
      message(FATAL_ERROR "Expected a checksum failure: ${diagnostic}")
    endif()
  else()
    file(READ "${dir}/report/dashboard.html" actual)
    if(NOT status STREQUAL "0" OR NOT actual STREQUAL "${expected}\n")
      message(FATAL_ERROR "Unexpected URG rules '${actual}': ${diagnostic}")
    endif()
  endif()
endfunction()

set(el "${dir}/fsm_exclusions.el")
set(manifest "${dir}/fsm_exclusions.sha256")
file(WRITE "${el}" "// MODULE: Ignored\n")
file(WRITE "${manifest}" "")
merge(ON reject) # Empty policy.
foreach(module IN ITEMS NewController Loader_2)
  file(WRITE "${dir}/${module}.sv" "module ${module}; endmodule\n")
  file(SHA256 "${dir}/${module}.sv" hash)
  file(APPEND "${el}" "CHECKSUM: \"1 2\"\nMODULE: ${module}\nFsm busy \"2\"\nTransition 'h1->'h0 \"1->0\"\n")
  merge(ON reject) # Missing manifest entry.
  file(APPEND "${manifest}" "${hash}  ${module}.sv\n")
  merge(ON "${el}")
endforeach()
file(READ "${manifest}" valid)
file(APPEND "${manifest}" "${hash}  Extra.sv\n")
merge(ON reject)
file(WRITE "${manifest}" "${valid}")
file(APPEND "${dir}/NewController.sv" "// RTL changed\n")
merge(ON reject)
merge(OFF "")
