add_library(cute_core STATIC
  chi_sn_core.cpp
  scoreboard.cpp
  sequence_format.cpp
  tilelink_memory.cpp
)
target_compile_features(cute_core PUBLIC cxx_std_11)
target_include_directories(cute_core PUBLIC "${PROJECT_SOURCE_DIR}/include" "${cute_generated_dir}")
target_include_directories(cute_core SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
target_compile_options(cute_core PRIVATE -Wall -Wextra -Wpedantic)
