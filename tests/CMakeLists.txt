# Verification harness self-tests.
add_test(NAME cute_smoke COMMAND cute_sim --cycles 8
  WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")
add_test(NAME coverage_normalize_policy
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/normalizer-test"
    -P "${PROJECT_SOURCE_DIR}/cmake/test_normalize_lcov.cmake"
)
