find_program(CUTE_VERILATOR_COVERAGE NAMES verilator_coverage
  HINTS "${VERILATOR_ROOT}/bin" REQUIRED)

# CTest writes all coverage shards to the top-level build directory.
add_custom_target(cute_coverage_clean
  COMMAND "${CMAKE_COMMAND}"
    "-DCOVERAGE_BINARY_DIR=${PROJECT_BINARY_DIR}"
    -P "${CMAKE_CURRENT_LIST_DIR}/clean_coverage.cmake"
  COMMENT "Removing coverage data from previous test runs"
  VERBATIM
)

add_custom_target(cute_coverage
  COMMAND "${CMAKE_COMMAND}"
    "-DVERILATOR_COVERAGE=${CUTE_VERILATOR_COVERAGE}"
    "-DCOVERAGE_BINARY_DIR=${PROJECT_BINARY_DIR}"
    -P "${CMAKE_CURRENT_LIST_DIR}/merge_coverage.cmake"
  COMMAND "${CMAKE_COMMAND}"
    "-DINFO_FILE=${PROJECT_BINARY_DIR}/coverage/cute.info"
    "-DHISTORY_FILE=${PROJECT_BINARY_DIR}/coverage-history.csv"
    -P "${CMAKE_CURRENT_LIST_DIR}/record_coverage.cmake"
  COMMENT "Merging and annotating Verilator coverage"
  VERBATIM
)
