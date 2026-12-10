# Both simulators use the same regression and suite labels.
function(cute_add_sequence_test name case_path)
  if(CUTE_BACKEND STREQUAL "vcs")
    set(runner "${PROJECT_BINARY_DIR}/simv")
  else()
    set(runner "$<TARGET_FILE:cute_sequence_runner>")
  endif()
  add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"
    "-DBUILD_DIR=${PROJECT_BINARY_DIR}" "-DBACKEND=${CUTE_BACKEND}" "-DWITH_L2=${cute_with_l2}"
    "-DSIMULATOR=${runner}" "-DCASE_FILE=${case_path}" "-DTEST_NAME=${name}"
    "-DCOVERAGE=${CUTE_COVERAGE}" -P "${PROJECT_SOURCE_DIR}/cmake/run_test.cmake")
  set_tests_properties("${name}" PROPERTIES TIMEOUT 1800)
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
  endforeach()
endfunction()

set(case_root "${CMAKE_CURRENT_SOURCE_DIR}/cases")
cute_add_sequence_suite(sequence "${case_root}/shared")
if(CUTE_BACKEND STREQUAL "vcs" AND NOT cute_with_l2)
  cute_add_sequence_suite(vcs "${case_root}/vcs")
endif()
if(CUTE_MXFP4)
  cute_add_sequence_suite(mxfp4 "${case_root}/mxfp4")
endif()
