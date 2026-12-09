# Verification harness self-tests.
find_package(Python3 3.7 REQUIRED COMPONENTS Interpreter)

add_test(NAME cute_smoke COMMAND cute_sim --cycles 8
  WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")

add_test(NAME coverage_normalize_policy
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/cmake/normalizer-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_normalize_lcov.cmake"
)

add_test(NAME randgen_selftest
  COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/stimuli/randgen/randgen.py" selftest
)
