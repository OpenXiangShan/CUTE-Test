# Verification harness self-tests.
find_package(Python3 3.7 REQUIRED COMPONENTS Interpreter)

if(TARGET cute_sim)
  add_test(NAME cute_smoke COMMAND cute_sim --cycles 8
    WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()

add_test(NAME coverage_normalize_policy
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/cmake/normalizer-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_normalize_lcov.cmake"
)

add_test(NAME randgen_selftest
  COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/stimuli/randgen/randgen.py" selftest
)

find_program(CUTE_TEST_BASH NAMES bash REQUIRED)
add_test(NAME vcs_nonsynth_coverage_filter
  COMMAND "${CUTE_TEST_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_vcs_nonsynth_coverage_filter.sh"
    "${PROJECT_SOURCE_DIR}/src/vcs/exclude_nonsynth_coverage.awk"
)
add_test(NAME vcs_fsm_exclusions
  COMMAND "${CUTE_TEST_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_vcs_fsm_exclusions.sh"
    "${PROJECT_SOURCE_DIR}/src/vcs/fsm_exclusions.el"
)
add_test(NAME vcs_run_case
  COMMAND "${CMAKE_COMMAND}" "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/vcs/runner-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_run_case.cmake"
)
