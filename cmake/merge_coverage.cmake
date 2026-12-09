file(GLOB COVERAGE_INPUTS
  "${COVERAGE_BINARY_DIR}/coverage.dat"
  "${COVERAGE_BINARY_DIR}/coverage.dat.*")
if(NOT COVERAGE_INPUTS)
  message(FATAL_ERROR
    "No coverage shards found. Run ctest in ${COVERAGE_BINARY_DIR} first.")
endif()

set(COVERAGE_OUTPUT_DIR "${COVERAGE_BINARY_DIR}/coverage")
file(MAKE_DIRECTORY "${COVERAGE_OUTPUT_DIR}")
set(MERGED_DATA "${COVERAGE_OUTPUT_DIR}/cute-merged.dat")

execute_process(
  COMMAND "${VERILATOR_COVERAGE}" --write "${MERGED_DATA}" ${COVERAGE_INPUTS}
  OUTPUT_QUIET
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(
  COMMAND "${VERILATOR_COVERAGE}" --write-info
          "${COVERAGE_OUTPUT_DIR}/cute.raw.info" "${MERGED_DATA}"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(
  COMMAND "${CMAKE_COMMAND}"
          -DINPUT_FILE=${COVERAGE_OUTPUT_DIR}/cute.raw.info
          -DOUTPUT_FILE=${COVERAGE_OUTPUT_DIR}/cute.info
          -P ${CMAKE_CURRENT_LIST_DIR}/normalize_lcov.cmake
  COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE "${COVERAGE_OUTPUT_DIR}/cute.raw.info")
execute_process(
  COMMAND "${VERILATOR_COVERAGE}" --annotate
          "${COVERAGE_OUTPUT_DIR}/annotated" "${MERGED_DATA}"
  OUTPUT_QUIET
  COMMAND_ERROR_IS_FATAL ANY)

message(STATUS "Coverage data: ${MERGED_DATA}")
message(STATUS "LCOV info: ${COVERAGE_OUTPUT_DIR}/cute.info")
message(STATUS "Annotated RTL: ${COVERAGE_OUTPUT_DIR}/annotated")
