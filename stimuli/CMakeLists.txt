# CUTE RTL regression suites run by the local Verilator backend.
function(cute_add_sequence_suite suite case_dir)
  file(GLOB cases LIST_DIRECTORIES false CONFIGURE_DEPENDS "${case_dir}/*.json")
  if(NOT cases)
    message(STATUS "No ${suite} cases found in ${case_dir}")
  endif()

  foreach(case_path IN LISTS cases)
    cmake_path(GET case_path STEM LAST_ONLY case_name)
    set(test_name "${suite}.${case_name}")
    add_test(NAME "${test_name}"
      COMMAND cute_sequence_runner --case "${case_path}" --coverage-file "coverage.dat.${test_name}"
      WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
    )
    set_tests_properties("${test_name}" PROPERTIES LABELS "${suite}")
  endforeach()
endfunction()

set(case_root "${CMAKE_CURRENT_SOURCE_DIR}/cases")
cute_add_sequence_suite(sequence "${case_root}/shared")
if(CUTE_MXFP4)
  cute_add_sequence_suite(mxfp4 "${case_root}/mxfp4")
endif()
