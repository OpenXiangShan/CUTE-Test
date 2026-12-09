# Both simulators use the same regression and suite labels.
function(cute_add_sequence_test name case_path)
  if(ARGV2 STREQUAL "golden")
    set(runner "$<TARGET_FILE:cute_sequence_runner>")
    if(CUTE_BACKEND STREQUAL "vcs")
      set(runner "${PROJECT_BINARY_DIR}/simv")
    endif()
    add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"
      "-DBUILD_DIR=${PROJECT_BINARY_DIR}" "-DBACKEND=${CUTE_BACKEND}" "-DMODE=golden"
      "-DSIMULATOR=${runner}" "-DCASE_FILE=${case_path}" "-DTEST_NAME=${name}"
      "-DCOVERAGE=${CUTE_COVERAGE}" -P "${PROJECT_SOURCE_DIR}/cmake/RunNemuTest.cmake")
    set_tests_properties("${name}" PROPERTIES LABELS "nemu;nemu_golden" TIMEOUT 1800
      SKIP_REGULAR_EXPRESSION "NEMU runtime test not selected")
    return()
  endif()
  if(CUTE_BACKEND STREQUAL "vcs")
    set(coverage_template "")
    if(CUTE_COVERAGE)
      set(coverage_template "${PROJECT_BINARY_DIR}/template.vdb")
    endif()
    add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"
      "-DSIMULATOR=${PROJECT_BINARY_DIR}/simv" "-DCASE_FILE=${case_path}"
      "-DRUN_DIR=${PROJECT_BINARY_DIR}/runs/${name}" "-DCOVERAGE_TEMPLATE=${coverage_template}"
      -P "${PROJECT_SOURCE_DIR}/cmake/RunVcsCase.cmake"
    )
    set_tests_properties("${name}" PROPERTIES TIMEOUT 1800)
  else()
    add_test(NAME "${name}"
      COMMAND cute_sequence_runner --case "${case_path}" --coverage-file "coverage.dat.${name}"
      WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
    )
  endif()
endfunction()

function(cute_add_sequence_suite suite case_dir)
  file(GLOB cases LIST_DIRECTORIES false CONFIGURE_DEPENDS "${case_dir}/*.json")
  if(NOT cases)
    message(STATUS "No ${suite} cases found in ${case_dir}")
  endif()

  foreach(case_path IN LISTS cases)
    cmake_path(GET case_path STEM LAST_ONLY case_name)
    set(test_name "${suite}.${case_name}")
    cute_add_sequence_test("${test_name}" "${case_path}")
    set_tests_properties("${test_name}" PROPERTIES LABELS "${suite}")
    if(suite STREQUAL "sequence" AND NOT (CUTE_BACKEND STREQUAL "vcs" AND cute_with_l2))
      cute_add_sequence_test("nemu.golden.${case_name}" "${case_path}" golden)
    endif()
  endforeach()
endfunction()

if(CUTE_CASE)
  cmake_path(ABSOLUTE_PATH CUTE_CASE BASE_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE case_path)
  if(NOT EXISTS "${case_path}" OR IS_DIRECTORY "${case_path}")
    message(FATAL_ERROR "CUTE_CASE must name an existing case file: '${case_path}'.")
  endif()
  cute_add_sequence_test(sequence.single "${case_path}")
  if(NOT (CUTE_BACKEND STREQUAL "vcs" AND cute_with_l2))
    cute_add_sequence_test(nemu.golden.single "${case_path}" golden)
  endif()
  return()
endif()

set(case_root "${CMAKE_CURRENT_SOURCE_DIR}/cases")
cute_add_sequence_suite(sequence "${case_root}/shared")
if(CUTE_BACKEND STREQUAL "vcs" AND NOT cute_with_l2)
  cute_add_sequence_suite(vcs "${case_root}/vcs")
endif()
if(CUTE_MXFP4)
  cute_add_sequence_suite(mxfp4 "${case_root}/mxfp4")
endif()
