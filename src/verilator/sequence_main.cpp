#include <getopt.h>

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "cute_emu.h"
#include "nemu_golden_reference.h"
#include "sequence.h"

namespace {

void print_help(const char* program) {
  std::cout << "Usage: " << program
            << " --case PATH [--coverage-file PATH]"
               " [--nemu-golden PATH]\n";
}

// Waveform support: dumping requires a trace-enabled build
// (CUTE_TEST_TRACE=ON) plus CUTE_WAVE_BEGIN in the environment; set
// CUTE_WAVE_END to stop early and CUTE_WAVE_FILE to rename cute.vcd.
void apply_wave_config(cute::verification::EmuConfig* config) {
  const char* begin = std::getenv("CUTE_WAVE_BEGIN");
  if (begin == nullptr) return;
  config->wave_begin = std::strtoull(begin, nullptr, 0);
  const char* end = std::getenv("CUTE_WAVE_END");
  config->wave_end = end != nullptr ? std::strtoull(end, nullptr, 0)
                                    : config->max_cycles;
  if (config->wave_end <= config->wave_begin) config->wave_end = config->max_cycles;
  const char* file = std::getenv("CUTE_WAVE_FILE");
  if (file != nullptr && *file != '\0') config->wave_file = file;
  std::cerr << "wave: " << config->wave_file << " ["
            << config->wave_begin << ", " << config->wave_end << "]\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string case_path;
  std::string coverage_file;
  std::string nemu_golden_path;
  const option options[] = {{"case", required_argument, nullptr, 'c'},
                            {"coverage-file", required_argument, nullptr, 'o'},
                            {"nemu-golden", required_argument, nullptr, 'g'},
                            {"help", no_argument, nullptr, 'h'},
                            {nullptr, 0, nullptr, 0}};
  while (true) {
    const int value = getopt_long(argc, argv, "c:o:g:h", options, nullptr);
    if (value == -1) break;
    if (value == 'c') {
      case_path = optarg;
    } else if (value == 'o') {
      coverage_file = optarg;
    } else if (value == 'g') {
      nemu_golden_path = optarg;
    } else {
      print_help(argv[0]);
      return value == 'h' ? 0 : 2;
    }
  }
  if (case_path.empty() || optind != argc) {
    print_help(argv[0]);
    return 2;
  }

  try {
    const auto sequence = cute::verification::load_sequence_json(case_path);
    std::vector<cute::verification::SequenceMemoryExpect>
        golden_expectations;
    if (!nemu_golden_path.empty()) {
      // Golden executes before the normal SequenceExecutor preflight.
      const auto error = msync_error(sequence);
      if (!error.empty()) {
        std::cerr << case_path << ": " << error << '\n';
        return 1;
      }
      std::string golden_error;
      using cute::verification::GoldenMode;
      const auto mode = CUTE_TEST_WITH_L2 ? GoldenMode::kTestTopWithL2 : GoldenMode::kTestTop;
      if (!cute::verification::generate_nemu_golden_expectations(
              sequence, nemu_golden_path, &golden_expectations,
              &golden_error, mode)) {
        std::cerr << case_path << ": NEMU golden model failed: "
                  << golden_error << '\n';
        return 1;
      }
    }

    cute::verification::EmuConfig config;
    config.coverage_file = coverage_file;
    apply_wave_config(&config);
    cute::verification::CuteEmu emu(config);
    for (const auto& expectation : sequence.memory_expect) {
      emu.scoreboard().expect_memory(expectation.address, expectation.bytes);
    }
    for (const auto& expectation : golden_expectations) {
      emu.scoreboard().expect_memory(expectation.address, expectation.bytes);
    }
    const auto result = cute::verification::SequenceExecutor{}.run(emu, sequence);
    if (!result.passed) {
      std::cerr << case_path << ": " << result.message << '\n';
      return 1;
    }
    const auto report = emu.check_results();
    if (!report.passed) {
      std::cerr << case_path << ": scoreboard failed:\n" << report.message;
      return 1;
    }
    std::cout << sequence.name << ": accepted " << result.accepted_operations
              << " operations in " << result.cycle_count << " cycles";
    if (!nemu_golden_path.empty()) {
      std::cout << "; NEMU compared " << golden_expectations.size()
                << " store row(s)";
    }
    std::cout << '\n';
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
  }
  return 0;
}
