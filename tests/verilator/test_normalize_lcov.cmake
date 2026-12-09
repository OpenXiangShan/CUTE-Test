if(NOT DEFINED TEST_BINARY_DIR)
  message(FATAL_ERROR "TEST_BINARY_DIR is required")
endif()

file(MAKE_DIRECTORY "${TEST_BINARY_DIR}")
set(SOURCE_FILE "${TEST_BINARY_DIR}/normalize_fixture.sv")
set(INPUT_FILE "${TEST_BINARY_DIR}/normalize_fixture.raw.info")
set(OUTPUT_FILE "${TEST_BINARY_DIR}/normalize_fixture.info")

file(WRITE "${SOURCE_FILE}" [=[module normalize_fixture;
  wire functional_hit = 1'b1;
`ifndef SYNTHESIS
  always @(*) begin
    if (1'b0)
      $fatal;
  end
`endif
  wire functional_miss = 1'b0;
endmodule
]=])
file(WRITE "${INPUT_FILE}"
  "TN:normalizer-test\n"
  "SF:${SOURCE_FILE}\n"
  "DA:2,3\n"
  "DA:4,0\n"
  "DA:5,0\n"
  "DA:6,0\n"
  "DA:9,0\n"
  "LF:5\n"
  "LH:1\n"
  "end_of_record\n")

execute_process(
  COMMAND "${CMAKE_COMMAND}"
          "-DINPUT_FILE=${INPUT_FILE}"
          "-DOUTPUT_FILE=${OUTPUT_FILE}"
          -P "${CMAKE_CURRENT_LIST_DIR}/../../cmake/normalize_lcov.cmake"
  OUTPUT_QUIET
  COMMAND_ERROR_IS_FATAL ANY)

file(READ "${OUTPUT_FILE}" NORMALIZED)
if(NOT NORMALIZED MATCHES "DA:2,3")
  message(FATAL_ERROR "Functional hit line was removed")
endif()
if(NOT NORMALIZED MATCHES "DA:9,0")
  message(FATAL_ERROR "Functional miss line was removed")
endif()
if(NORMALIZED MATCHES "DA:(4|5|6),")
  message(FATAL_ERROR "Non-synthesizable line remained in normalized LCOV")
endif()
if(NOT NORMALIZED MATCHES "LF:2\nLH:1\nend_of_record")
  message(FATAL_ERROR "Unexpected normalized summary:\n${NORMALIZED}")
endif()
