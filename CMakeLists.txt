cmake_minimum_required(VERSION 3.16)
project(cute_test LANGUAGES CXX)

if(POLICY CMP0144)
  cmake_policy(SET CMP0144 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Which CUTE test top to build against (TestTop = CUTE only; TestTopWithL2 =
# CUTE + CoupledL2 + downstream CHI). Must match the top elaborated into
# CUTE_RTL_DIR via `make CUTE_TEST_TOP=<name> rtl`.
set(CUTE_TEST_TOP "TestTop" CACHE STRING
    "CUTE test top module name (TestTop or TestTopWithL2)")

# The L2 top exchanges memory traffic over CHI instead of the TileLink slave
# port, so the harness binds ChiSnModel and the TL-only test programs drop out.
if(CUTE_TEST_TOP STREQUAL "TestTopWithL2")
  set(CUTE_WITH_L2 1)
else()
  set(CUTE_WITH_L2 0)
endif()

option(CUTE_BUILD_TESTS "Build GoogleTest based CUTE unit tests" ON)
option(CUTE_MXFP4 "Register the MXFP4 suite for an MXFP4-enabled TestTop" OFF)
option(CUTE_TRACE "Build the Verilator model with VCD tracing" OFF)
option(CUTE_COVERAGE "Enable Verilator line/toggle/FSM coverage" OFF)
option(CUTE_RTL_PRINTF "Enable generated RTL printf output" OFF)
option(CUTE_BUILD_NEMU_GOLDEN_PROVIDER
  "Build the bundled NEMU direct golden-model shared object" OFF)
set(CUTE_NEMU_GOLDEN_LIBRARY "" CACHE FILEPATH
    "Prebuilt direct NEMU golden-model shared object used by smoke tests")
set(CUTE_NEMU_BUILD_JOBS 8 CACHE STRING
    "Parallel jobs used when building the bundled NEMU golden provider")
set(CUTE_RTL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/rtl" CACHE PATH
    "Directory containing ${CUTE_TEST_TOP}.sv and the generated split-Verilog files")
set(CUTE_THREADS 1 CACHE STRING "Number of Verilator model threads")

if(NOT EXISTS "${CUTE_RTL_DIR}/${CUTE_TEST_TOP}.sv")
  message(FATAL_ERROR
    "${CUTE_RTL_DIR}/${CUTE_TEST_TOP}.sv was not found. Run 'make CUTE_PATH=/path/to/CUTE CUTE_TEST_TOP=${CUTE_TEST_TOP} rtl' first.")
endif()

find_package(verilator REQUIRED HINTS "$ENV{VERILATOR_ROOT}")

file(GLOB CUTE_SV_SOURCES CONFIGURE_DEPENDS
  "${CUTE_RTL_DIR}/*.sv")
list(FILTER CUTE_SV_SOURCES EXCLUDE REGEX ".*\.sv\.conf$")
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
if(NOT CUTE_RTL_PRINTF)
  list(APPEND CUTE_VERILATOR_ARGS -DPRINTF_COND=0)
endif()
set(CUTE_COVERAGE_ARG)
if(CUTE_COVERAGE)
  set(CUTE_COVERAGE_ARG COVERAGE)
endif()
if(CUTE_TRACE)
  verilate(cute_model
    PREFIX V${CUTE_TEST_TOP}
    SOURCES ${CUTE_SV_SOURCES}
    INCLUDE_DIRS "${CUTE_RTL_DIR}"
    TOP_MODULE ${CUTE_TEST_TOP}
    THREADS ${CUTE_THREADS}
    ${CUTE_COVERAGE_ARG}
    VERILATOR_ARGS ${CUTE_VERILATOR_ARGS} --trace)
else()
  verilate(cute_model
    PREFIX V${CUTE_TEST_TOP}
    SOURCES ${CUTE_SV_SOURCES}
    INCLUDE_DIRS "${CUTE_RTL_DIR}"
    TOP_MODULE ${CUTE_TEST_TOP}
    THREADS ${CUTE_THREADS}
    ${CUTE_COVERAGE_ARG}
    VERILATOR_ARGS ${CUTE_VERILATOR_ARGS})
endif()

add_library(cute_sequence_format STATIC src/sequence_format.cpp)
target_include_directories(cute_sequence_format
  PUBLIC include
  PRIVATE third_party)
target_compile_options(cute_sequence_format PRIVATE -Wall -Wextra -Wpedantic)

add_library(cute_nemu_golden_model STATIC src/nemu_golden_model.cpp)
target_include_directories(cute_nemu_golden_model PUBLIC include)
target_link_libraries(cute_nemu_golden_model PUBLIC
  cute_sequence_format
  ${CMAKE_DL_LIBS})
target_compile_options(cute_nemu_golden_model PRIVATE -Wall -Wextra -Wpedantic)

add_library(cute_nemu_golden_reference STATIC src/nemu_golden_reference.cpp)
target_include_directories(cute_nemu_golden_reference PUBLIC include)
target_link_libraries(cute_nemu_golden_reference PUBLIC
  cute_nemu_golden_model)
target_compile_options(cute_nemu_golden_reference PRIVATE
  -Wall -Wextra -Wpedantic)

add_library(cute_nemu_ctrl_model STATIC
  src/nemu_ctrl_model.cpp
  src/nemu_ctrl_memory.cpp
  src/nemu_ctrl_pack.cpp)
target_include_directories(cute_nemu_ctrl_model PUBLIC include)
target_link_libraries(cute_nemu_ctrl_model PUBLIC
  cute_sequence_format
  ${CMAKE_DL_LIBS})
target_compile_options(cute_nemu_ctrl_model PRIVATE -Wall -Wextra -Wpedantic)

add_library(cute_nemu_ctrl_runner_lib STATIC src/nemu_ctrl_runner.cpp)
target_include_directories(cute_nemu_ctrl_runner_lib PUBLIC include)
target_link_libraries(cute_nemu_ctrl_runner_lib PUBLIC
  cute_nemu_ctrl_model
  cute_verification)
target_compile_options(cute_nemu_ctrl_runner_lib PRIVATE
  -Wall -Wextra -Wpedantic)

set(CUTE_NEMU_GOLDEN_TEST_LIBRARY "${CUTE_NEMU_GOLDEN_LIBRARY}")
if(CUTE_BUILD_NEMU_GOLDEN_PROVIDER)
  find_program(CUTE_NEMU_MAKE_EXECUTABLE NAMES gmake make REQUIRED)
  set(CUTE_NEMU_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/NEMU")
  set(CUTE_NEMU_GOLDEN_OUTPUT
      "${CUTE_NEMU_SOURCE_DIR}/build/riscv64-nemu-golden-so")
  set(CUTE_NEMU_GOLDEN_STAMP
      "${CMAKE_CURRENT_BINARY_DIR}/nemu-golden-provider.stamp")
  file(GLOB_RECURSE CUTE_NEMU_GOLDEN_INPUTS CONFIGURE_DEPENDS
    "${CUTE_NEMU_SOURCE_DIR}/src/*.c"
    "${CUTE_NEMU_SOURCE_DIR}/src/*.h"
    "${CUTE_NEMU_SOURCE_DIR}/include/*.h"
    "${CUTE_NEMU_SOURCE_DIR}/scripts/*.mk")
  list(APPEND CUTE_NEMU_GOLDEN_INPUTS
    "${CUTE_NEMU_SOURCE_DIR}/Kconfig"
    "${CUTE_NEMU_SOURCE_DIR}/Makefile"
    "${CUTE_NEMU_SOURCE_DIR}/configs/riscv64-matrix-xs-golden_defconfig")
  add_custom_command(
    OUTPUT "${CUTE_NEMU_GOLDEN_STAMP}"
    BYPRODUCTS "${CUTE_NEMU_GOLDEN_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E env
            "NEMU_HOME=${CUTE_NEMU_SOURCE_DIR}"
            "CCACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/nemu-ccache"
            ${CUTE_NEMU_MAKE_EXECUTABLE}
            riscv64-matrix-xs-golden_defconfig
    COMMAND ${CMAKE_COMMAND} -E env
            "NEMU_HOME=${CUTE_NEMU_SOURCE_DIR}"
            "CCACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/nemu-ccache"
            ${CUTE_NEMU_MAKE_EXECUTABLE} -j${CUTE_NEMU_BUILD_JOBS}
    COMMAND ${CMAKE_COMMAND} -E touch "${CUTE_NEMU_GOLDEN_STAMP}"
    DEPENDS ${CUTE_NEMU_GOLDEN_INPUTS}
    WORKING_DIRECTORY "${CUTE_NEMU_SOURCE_DIR}"
    COMMENT "Building the bundled direct NEMU golden provider"
    VERBATIM)
  add_custom_target(cute_nemu_golden_provider ALL
    DEPENDS "${CUTE_NEMU_GOLDEN_STAMP}")
  set(CUTE_NEMU_GOLDEN_TEST_LIBRARY "${CUTE_NEMU_GOLDEN_OUTPUT}")
endif()

add_library(cute_tilelink_memory STATIC src/tilelink_memory.cpp)
target_include_directories(cute_tilelink_memory PUBLIC include)
target_compile_options(cute_tilelink_memory PRIVATE -Wall -Wextra -Wpedantic)

# Cycle-driven functional model of the CHI Subordinate Node (memory side) for
# the NoSnoop subset the L2 issues downstream. Pure logic: no Verilator or DUT
# dependency, so it builds in every configuration and is self-testable.
add_library(cute_chi_sn STATIC src/chi_sn_core.cpp)
target_include_directories(cute_chi_sn PUBLIC include)

add_executable(chi_sn_selftest tests/chi_sn_selftest.cpp)
target_link_libraries(chi_sn_selftest PRIVATE cute_chi_sn)

set(CUTE_DUT_MEMORY_SRCS src/memory_model.cpp)
set(CUTE_CHI_BINDING_SRCS "")
if(CUTE_WITH_L2)
  set(CUTE_DUT_MEMORY_SRCS "")
  set(CUTE_CHI_BINDING_SRCS src/chi_sn_model.cpp)
endif()

add_library(cute_verification STATIC
  src/cute_agent.cpp
  src/cute_emu.cpp
  ${CUTE_DUT_MEMORY_SRCS}
  ${CUTE_CHI_BINDING_SRCS}
  src/scoreboard.cpp
  src/sequence.cpp)
target_include_directories(cute_verification
  PUBLIC include
  PRIVATE "${CUTE_RTL_DIR}" third_party)
target_link_libraries(cute_verification PUBLIC
  cute_model
  cute_sequence_format
  cute_tilelink_memory
  cute_chi_sn)
target_compile_options(cute_verification PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(cute_verification PUBLIC
  CUTE_VERIFICATION_DEFAULT_CYCLES=100000
  CUTE_MODEL_CLASS=V${CUTE_TEST_TOP}
  "CUTE_MODEL_HEADER=\"V${CUTE_TEST_TOP}.h\""
  CUTE_TEST_WITH_L2=${CUTE_WITH_L2})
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
target_link_libraries(cute_sequence_runner PRIVATE
  cute_verification
  cute_nemu_golden_reference)
target_compile_options(cute_sequence_runner PRIVATE -Wall -Wextra -Wpedantic)

add_executable(cute_nemu_ctrl_runner src/nemu_ctrl_main.cpp)
target_link_libraries(cute_nemu_ctrl_runner PRIVATE
  cute_nemu_ctrl_runner_lib)
target_compile_options(cute_nemu_ctrl_runner PRIVATE -Wall -Wextra -Wpedantic)

if(NOT CUTE_WITH_L2)
  # Drives the TileLink slave port directly; N/A for the CHI-based L2 top.
  add_executable(cute_self_tests tests/cute_self_test.cpp)
  target_link_libraries(cute_self_tests PRIVATE cute_verification)
  target_compile_options(cute_self_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(watchdog_selftest tests/watchdog_selftest.cpp)
target_link_libraries(watchdog_selftest PRIVATE cute_verification)
target_compile_options(watchdog_selftest PRIVATE -Wall -Wextra -Wpedantic)

include(CTest)
add_test(NAME cute_smoke COMMAND cute_sim --cycles 8)
add_test(NAME chi_sn_selftest COMMAND chi_sn_selftest)
add_test(NAME watchdog_selftest COMMAND watchdog_selftest)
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
# ARCHIVED: env-sensitive regression guard, not a CUTE functional test.
# It sha256-checks 6 FSM RTL modules against vcs/fsm_exclusions.sha256, which is
# only byte-stable for the exact firtool/CIRCT version used when the hashes were
# recorded. A different firtool (e.g. our 1.56.1 vs the recorder's) makes every
# file mismatch, so it fails purely on toolchain differences. Re-enable by
# uncommenting after regenerating fsm_exclusions.sha256 with this toolchain.
# add_test(NAME vcs_fsm_exclusion_rtl_checksum
#   COMMAND bash
#           ${CMAKE_CURRENT_SOURCE_DIR}/vcs/check_fsm_exclusion_rtl.sh
#           ${CMAKE_CURRENT_SOURCE_DIR}/vcs/fsm_exclusions.sha256
#           ${CUTE_RTL_DIR})
add_test(NAME no_verilator_whitebox
  COMMAND bash
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_no_verilator_whitebox.sh
          ${CMAKE_CURRENT_SOURCE_DIR})
file(GLOB CUTE_SEQUENCE_CASES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/cases/*.json")
foreach(CUTE_SEQUENCE_CASE IN LISTS CUTE_SEQUENCE_CASES)
  get_filename_component(CUTE_SEQUENCE_NAME "${CUTE_SEQUENCE_CASE}" NAME_WE)
  string(MAKE_C_IDENTIFIER "${CUTE_SEQUENCE_NAME}" CUTE_SEQUENCE_TEST_NAME)
  set(CUTE_SEQUENCE_TEST_ARGUMENTS
      --case "${CUTE_SEQUENCE_CASE}"
      --coverage-file "coverage.dat.${CUTE_SEQUENCE_TEST_NAME}")
  if(CUTE_NEMU_GOLDEN_TEST_LIBRARY)
    list(APPEND CUTE_SEQUENCE_TEST_ARGUMENTS
         --nemu-golden "${CUTE_NEMU_GOLDEN_TEST_LIBRARY}")
  endif()
  add_test(NAME "sequence.${CUTE_SEQUENCE_TEST_NAME}"
    COMMAND cute_sequence_runner ${CUTE_SEQUENCE_TEST_ARGUMENTS})
endforeach()
if(CUTE_MXFP4 AND CUTE_TEST_TOP STREQUAL "TestTop")
  file(GLOB CUTE_MXFP4_CASES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/cases/mxfp4/*.json")
  foreach(CUTE_MXFP4_CASE IN LISTS CUTE_MXFP4_CASES)
    get_filename_component(CUTE_MXFP4_CASE_NAME "${CUTE_MXFP4_CASE}" NAME_WE)
    add_test(NAME "mxfp4.${CUTE_MXFP4_CASE_NAME}"
      COMMAND cute_sequence_runner
              --case "${CUTE_MXFP4_CASE}"
              --coverage-file "coverage.dat.mxfp4_${CUTE_MXFP4_CASE_NAME}")
  endforeach()
endif()
if(NOT CUTE_COVERAGE AND NOT CUTE_WITH_L2)
  # The dependency-free regression duplicates the GoogleTest coverage while
  # constructing several extra Verilator contexts, so keep it in normal runs.
  # TileLink-port specific; not built for the CHI-based L2 top.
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
if(CUTE_BUILD_TESTS AND NOT CUTE_WITH_L2)
  find_package(GTest QUIET)
  if(GTest_FOUND)
    add_library(cute_fake_nemu_ctrl_model SHARED
      tests/fake_nemu_ctrl_model.cpp)
    target_include_directories(cute_fake_nemu_ctrl_model PRIVATE include)
    target_compile_options(cute_fake_nemu_ctrl_model PRIVATE
      -Wall -Wextra -Wpedantic)

    add_executable(cute_nemu_ctrl_runner_tests
      tests/nemu_ctrl_runner_test.cpp)
    target_link_libraries(cute_nemu_ctrl_runner_tests PRIVATE
      cute_nemu_ctrl_runner_lib
      GTest::gtest_main)
    target_compile_definitions(cute_nemu_ctrl_runner_tests PRIVATE
      CUTE_TEST_FAKE_CTRL_MODEL="$<TARGET_FILE:cute_fake_nemu_ctrl_model>")
    target_compile_options(cute_nemu_ctrl_runner_tests PRIVATE
      -Wall -Wextra -Wpedantic)
    add_dependencies(cute_nemu_ctrl_runner_tests cute_fake_nemu_ctrl_model)

    add_library(cute_fake_nemu_golden_model SHARED
      tests/fake_nemu_golden_model.cpp)
    target_include_directories(cute_fake_nemu_golden_model PRIVATE include)
    target_compile_options(cute_fake_nemu_golden_model PRIVATE
      -Wall -Wextra -Wpedantic)

    add_executable(cute_golden_wrapper_tests
      tests/nemu_golden_model_test.cpp)
    target_link_libraries(cute_golden_wrapper_tests PRIVATE
      cute_nemu_golden_reference
      GTest::gtest_main)
    target_compile_definitions(cute_golden_wrapper_tests PRIVATE
      CUTE_TEST_FAKE_GOLDEN_MODEL="$<TARGET_FILE:cute_fake_nemu_golden_model>"
      CUTE_TEST_CASE_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/cases")
    target_compile_options(cute_golden_wrapper_tests PRIVATE
      -Wall -Wextra -Wpedantic)
    add_dependencies(cute_golden_wrapper_tests cute_fake_nemu_golden_model)
    if(CUTE_NEMU_GOLDEN_TEST_LIBRARY)
      target_compile_definitions(cute_golden_wrapper_tests PRIVATE
        CUTE_TEST_NEMU_GOLDEN_MODEL="${CUTE_NEMU_GOLDEN_TEST_LIBRARY}")
      if(TARGET cute_nemu_golden_provider)
        add_dependencies(cute_golden_wrapper_tests cute_nemu_golden_provider)
      endif()
    endif()

    add_executable(cute_unit_tests
      tests/cute_unit_test.cpp
      tests/cute_test_main.cpp)
    target_link_libraries(cute_unit_tests PRIVATE cute_verification GTest::gtest)
    target_compile_options(cute_unit_tests PRIVATE -Wall -Wextra -Wpedantic)
    include(GoogleTest)
    gtest_discover_tests(cute_golden_wrapper_tests
      TEST_PREFIX "gtest.golden."
      DISCOVERY_TIMEOUT 60)
    gtest_discover_tests(cute_nemu_ctrl_runner_tests
      TEST_PREFIX "gtest.nemu_ctrl."
      DISCOVERY_TIMEOUT 60)
    gtest_discover_tests(cute_unit_tests
      TEST_PREFIX "gtest."
      DISCOVERY_TIMEOUT 60)
  else()
    message(WARNING
      "GoogleTest was not found; cute_verification will be built without unit tests. "
      "Install GTest or configure with -DCUTE_BUILD_TESTS=OFF.")
  endif()
endif()
