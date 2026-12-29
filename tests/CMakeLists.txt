# Verification harness self-tests.
find_package(Python3 3.7 REQUIRED COMPONENTS Interpreter)

if(NOT cute_with_l2)
  add_test(NAME msync_bindings COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/msync"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/core/test_msync.cmake")
  add_executable(msync_selftest core/msync_selftest.cpp)
  target_link_libraries(msync_selftest PRIVATE cute_nemu_ctrl)
  add_test(NAME msync_selftest COMMAND msync_selftest)
endif()

if(TARGET cute_sim)
  add_test(NAME cute_smoke COMMAND cute_sim --cycles 8
    WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()

add_executable(chi_sn_selftest core/chi_sn_selftest.cpp)
target_link_libraries(chi_sn_selftest PRIVATE cute_core)
add_test(NAME chi_sn_selftest COMMAND chi_sn_selftest)

add_executable(watchdog_selftest core/watchdog_selftest.cpp)
target_link_libraries(watchdog_selftest PRIVATE cute_core)
if(TARGET cute_verification)
  target_link_libraries(watchdog_selftest PRIVATE cute_verification)
  target_compile_definitions(watchdog_selftest PRIVATE CUTE_TEST_WATCHDOG_INTEGRATION)
endif()
add_test(NAME watchdog_selftest COMMAND watchdog_selftest
  WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")

if(TARGET cute_verification AND NOT cute_with_l2 AND NOT CUTE_COVERAGE)
  # The standalone TileLink checks duplicate the GoogleTest coverage.
  add_executable(cute_self_tests verilator/cute_self_test.cpp)
  target_link_libraries(cute_self_tests PRIVATE cute_verification)
  add_test(NAME cute_self_tests COMMAND cute_self_tests
    WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()

add_test(NAME coverage_normalize_policy
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/verilator/normalizer-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/verilator/test_normalize_lcov.cmake"
)

add_test(NAME randgen_selftest
  COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/randgen/randgen.py" selftest
)

find_program(CUTE_TEST_BASH NAMES bash REQUIRED)
add_test(NAME no_verilator_whitebox
  COMMAND "${CUTE_TEST_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/verilator/test_no_verilator_whitebox.sh"
    "${PROJECT_SOURCE_DIR}"
)
add_test(NAME vcs_nonsynth_coverage_filter
  COMMAND "${CUTE_TEST_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_vcs_nonsynth_coverage_filter.sh"
    "${PROJECT_SOURCE_DIR}/src/vcs/policy/exclude_nonsynth_coverage.awk"
)
add_test(NAME vcs_fsm_exclusions
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/vcs/fsm-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_fsm_exclusions.cmake"
)
add_test(NAME vcs_fsm_exclusion_tool
  COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_update_fsm_exclusions.py"
)
add_test(NAME vcs_run_case
  COMMAND "${CMAKE_COMMAND}" "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/vcs/runner-test"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/vcs/test_run_case.cmake"
)

find_package(GTest QUIET)
if(GTest_FOUND)
  if(TARGET cute_verification AND NOT cute_with_l2)
    add_executable(cute_unit_tests verilator/cute_unit_test.cpp verilator/cute_test_main.cpp)
    target_link_libraries(cute_unit_tests PRIVATE cute_verification GTest::gtest)
    target_compile_definitions(cute_unit_tests PRIVATE "CUTE_TEST_SOURCE_DIR=\"${PROJECT_SOURCE_DIR}\"")
    include(GoogleTest)
    gtest_discover_tests(cute_unit_tests TEST_PREFIX "gtest."
      WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" DISCOVERY_TIMEOUT 60)
  endif()

  foreach(mode IN ITEMS golden ctrl)
    add_library(cute_fake_nemu_${mode} SHARED "nemu/fake_nemu_${mode}_model.cpp")
    target_include_directories(cute_fake_nemu_${mode} PRIVATE "${PROJECT_SOURCE_DIR}/include")
  endforeach()

  # Keep a provider without the optional symbols for v1 compatibility coverage.
  add_library(cute_fake_golden_extended SHARED nemu/fake_nemu_golden_model.cpp)
  target_include_directories(cute_fake_golden_extended PRIVATE "${PROJECT_SOURCE_DIR}/include")
  target_compile_definitions(cute_fake_golden_extended PRIVATE CUTE_FAKE_GOLDEN_EXTENSIONS)
  add_executable(cute_nemu_golden_tests nemu/nemu_golden_model_test.cpp)
  target_link_libraries(cute_nemu_golden_tests PRIVATE cute_nemu_golden GTest::gtest_main)
  target_compile_definitions(cute_nemu_golden_tests PRIVATE
    "CUTE_TEST_FAKE_GOLDEN_MODEL=\"$<TARGET_FILE:cute_fake_nemu_golden>\""
    "CUTE_TEST_EXTENDED_GOLDEN_MODEL=\"$<TARGET_FILE:cute_fake_golden_extended>\""
    "CUTE_TEST_DATA_DIRECTORY=\"${PROJECT_SOURCE_DIR}/tests/data\"")
  add_dependencies(cute_nemu_golden_tests cute_fake_nemu_golden cute_fake_golden_extended)
  add_test(NAME nemu_golden_wrapper COMMAND cute_nemu_golden_tests --gtest_filter=-NemuGoldenReference.*)
  add_test(NAME nemu.golden.provider COMMAND "${CMAKE_COMMAND}"
    "-DGOLDEN_SELFTEST=$<TARGET_FILE:cute_nemu_golden_tests>"
    -P "${PROJECT_SOURCE_DIR}/cmake/run_test.cmake")
  set_tests_properties(nemu.golden.provider PROPERTIES
    SKIP_REGULAR_EXPRESSION "NEMU runtime test not selected")

  add_executable(cute_nemu_ctrl_tests nemu/nemu_ctrl_runner_test.cpp)
  target_link_libraries(cute_nemu_ctrl_tests PRIVATE cute_nemu_ctrl GTest::gtest_main)
  target_compile_definitions(cute_nemu_ctrl_tests PRIVATE
    "CUTE_TEST_FAKE_CTRL_MODEL=\"$<TARGET_FILE:cute_fake_nemu_ctrl>\"")
  add_dependencies(cute_nemu_ctrl_tests cute_fake_nemu_ctrl)
  if(TARGET cute_nemu_ctrl_run)
    target_link_libraries(cute_nemu_ctrl_tests PRIVATE cute_nemu_ctrl_run)
    target_compile_definitions(cute_nemu_ctrl_tests PRIVATE CUTE_TEST_NEMU_CTRL_RUNNER)
  endif()
  add_test(NAME nemu_ctrl_wrapper COMMAND cute_nemu_ctrl_tests)
else()
  message(STATUS "GoogleTest not found; GoogleTest-based self-tests are unavailable.")
endif()
