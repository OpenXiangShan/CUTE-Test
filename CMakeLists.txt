cmake_minimum_required(VERSION 3.16)
project(cute_test LANGUAGES CXX)

if(POLICY CMP0144)
  cmake_policy(SET CMP0144 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CUTE_BUILD_TESTS "Build GoogleTest based CUTE unit tests" ON)
option(CUTE_TRACE "Build the Verilator model with VCD tracing" OFF)
option(CUTE_COVERAGE "Enable Verilator line/toggle/FSM coverage" OFF)
set(CUTE_RTL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/rtl" CACHE PATH
    "Directory containing TestTop.sv and the generated split-Verilog files")
set(CUTE_THREADS 1 CACHE STRING "Number of Verilator model threads")

if(NOT EXISTS "${CUTE_RTL_DIR}/TestTop.sv")
  message(FATAL_ERROR
    "${CUTE_RTL_DIR}/TestTop.sv was not found. Run 'make CUTE_PATH=/path/to/CUTE rtl' first.")
endif()

find_package(verilator REQUIRED HINTS "$ENV{VERILATOR_ROOT}")

file(GLOB CUTE_SV_SOURCES CONFIGURE_DEPENDS
  "${CUTE_RTL_DIR}/*.sv")
list(FILTER CUTE_SV_SOURCES EXCLUDE REGEX ".*TestTop\.sv\.conf$")
if(NOT CUTE_SV_SOURCES)
  message(FATAL_ERROR "No split-Verilog sources found in ${CUTE_RTL_DIR}")
endif()

add_library(cute_model STATIC)
set(CUTE_VERILATOR_ARGS
  -Wno-fatal
  -Wno-WIDTH
  -Wno-UNOPTFLAT
  --bbox-unsup
  --x-assign fast
  --x-initial fast)
# The white-box tests access selected Verilated internals. Coverage
# instrumentation keeps that generated hierarchy stable across normal and
# coverage runs; CUTE_COVERAGE only controls shard collection and reporting.
set(CUTE_COVERAGE_ARG COVERAGE)
if(CUTE_TRACE)
  verilate(cute_model
    PREFIX VTestTop
    SOURCES ${CUTE_SV_SOURCES}
    INCLUDE_DIRS "${CUTE_RTL_DIR}"
    TOP_MODULE TestTop
    THREADS ${CUTE_THREADS}
    ${CUTE_COVERAGE_ARG}
    VERILATOR_ARGS ${CUTE_VERILATOR_ARGS} --trace)
else()
  verilate(cute_model
    PREFIX VTestTop
    SOURCES ${CUTE_SV_SOURCES}
    INCLUDE_DIRS "${CUTE_RTL_DIR}"
    TOP_MODULE TestTop
    THREADS ${CUTE_THREADS}
    ${CUTE_COVERAGE_ARG}
    VERILATOR_ARGS ${CUTE_VERILATOR_ARGS})
endif()

add_library(cute_sequence_format STATIC src/sequence_format.cpp)
target_include_directories(cute_sequence_format
  PUBLIC include
  PRIVATE third_party)
target_compile_options(cute_sequence_format PRIVATE -Wall -Wextra -Wpedantic)

add_library(cute_tilelink_memory STATIC src/tilelink_memory.cpp)
target_include_directories(cute_tilelink_memory PUBLIC include)
target_compile_options(cute_tilelink_memory PRIVATE -Wall -Wextra -Wpedantic)

add_library(cute_verification STATIC
  src/cute_agent.cpp
  src/cute_emu.cpp
  src/memory_model.cpp
  src/scoreboard.cpp
  src/sequence.cpp)
target_include_directories(cute_verification
  PUBLIC include
  PRIVATE "${CUTE_RTL_DIR}" third_party)
target_link_libraries(cute_verification PUBLIC
  cute_model
  cute_sequence_format
  cute_tilelink_memory)
target_compile_options(cute_verification PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(cute_verification PUBLIC
  CUTE_VERIFICATION_DEFAULT_CYCLES=100000)
if(CUTE_COVERAGE)
  target_compile_definitions(cute_verification PUBLIC CUTE_VERIFICATION_COVERAGE=1)
else()
  target_compile_definitions(cute_verification PUBLIC CUTE_VERIFICATION_COVERAGE=0)
endif()
if(CUTE_TRACE)
  target_compile_definitions(cute_verification PUBLIC CUTE_VERIFICATION_TRACE=1)
else()
  target_compile_definitions(cute_verification PUBLIC CUTE_VERIFICATION_TRACE=0)
endif()

add_executable(cute_sim src/main.cpp)
target_link_libraries(cute_sim PRIVATE cute_verification)
target_compile_options(cute_sim PRIVATE -Wall -Wextra -Wpedantic)

add_executable(cute_sequence_runner src/sequence_main.cpp)
target_link_libraries(cute_sequence_runner PRIVATE cute_verification)
target_compile_options(cute_sequence_runner PRIVATE -Wall -Wextra -Wpedantic)

add_executable(cute_self_tests tests/cute_self_test.cpp)
target_link_libraries(cute_self_tests PRIVATE cute_verification)
target_compile_options(cute_self_tests PRIVATE -Wall -Wextra -Wpedantic)

include(CTest)
add_test(NAME cute_smoke COMMAND cute_sim --cycles 8)
add_test(NAME coverage_normalize_policy
  COMMAND ${CMAKE_COMMAND}
          -DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/normalizer-test
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_normalize_lcov.cmake)
add_test(NAME vcs_nonsynth_coverage_filter
  COMMAND bash
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vcs_nonsynth_coverage_filter.sh
          ${CMAKE_CURRENT_SOURCE_DIR}/vcs/exclude_nonsynth_coverage.awk)
add_test(NAME vcs_fsm_exclusions
  COMMAND bash
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vcs_fsm_exclusions.sh
          ${CMAKE_CURRENT_SOURCE_DIR}/vcs/fsm_exclusions.el)
add_test(NAME vcs_fsm_exclusion_rtl_checksum
  COMMAND bash
          ${CMAKE_CURRENT_SOURCE_DIR}/vcs/check_fsm_exclusion_rtl.sh
          ${CMAKE_CURRENT_SOURCE_DIR}/vcs/fsm_exclusions.sha256
          ${CUTE_RTL_DIR})
file(GLOB CUTE_SEQUENCE_CASES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/cases/*.json")
foreach(CUTE_SEQUENCE_CASE IN LISTS CUTE_SEQUENCE_CASES)
  get_filename_component(CUTE_SEQUENCE_NAME "${CUTE_SEQUENCE_CASE}" NAME_WE)
  string(MAKE_C_IDENTIFIER "${CUTE_SEQUENCE_NAME}" CUTE_SEQUENCE_TEST_NAME)
  add_test(NAME "sequence.${CUTE_SEQUENCE_TEST_NAME}"
    COMMAND cute_sequence_runner --case "${CUTE_SEQUENCE_CASE}"
            --coverage-file "coverage.dat.${CUTE_SEQUENCE_TEST_NAME}")
endforeach()
if(NOT CUTE_COVERAGE)
  # The dependency-free regression duplicates the GoogleTest coverage while
  # constructing several extra Verilator contexts, so keep it in normal runs.
  add_test(NAME cute_self_tests COMMAND cute_self_tests)
endif()

if(CUTE_COVERAGE)
  find_program(VERILATOR_COVERAGE verilator_coverage REQUIRED)
  add_custom_target(cute_coverage_clean
    COMMAND ${CMAKE_COMMAND}
            -DCOVERAGE_BINARY_DIR=${CMAKE_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/clean_coverage.cmake
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Removing coverage data from previous test runs")
  add_custom_target(cute_coverage
    COMMAND ${CMAKE_COMMAND}
            -DVERILATOR_COVERAGE=${VERILATOR_COVERAGE}
            -DCOVERAGE_BINARY_DIR=${CMAKE_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/merge_coverage.cmake
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMAND ${CMAKE_COMMAND}
            -DINFO_FILE=${CMAKE_BINARY_DIR}/coverage/cute.info
            -DHISTORY_FILE=${CMAKE_BINARY_DIR}/coverage-history.csv
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/record_coverage.cmake
    COMMENT "Merging and annotating Verilator coverage")
endif()
if(CUTE_BUILD_TESTS)
  find_package(GTest QUIET)
  if(GTest_FOUND)
    add_executable(cute_unit_tests
      tests/cute_unit_test.cpp
      tests/cute_test_main.cpp)
    target_link_libraries(cute_unit_tests PRIVATE cute_verification GTest::gtest)
    target_compile_options(cute_unit_tests PRIVATE -Wall -Wextra -Wpedantic)
    include(GoogleTest)
    gtest_discover_tests(cute_unit_tests
      TEST_PREFIX "gtest."
      DISCOVERY_TIMEOUT 60)
  else()
    message(WARNING
      "GoogleTest was not found; cute_verification will be built without unit tests. "
      "Install GTest or configure with -DCUTE_BUILD_TESTS=OFF.")
  endif()
endif()
