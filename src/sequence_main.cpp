#include <getopt.h>

#include <exception>
#include <iostream>
#include <string>

#include "cute_verification/cute_emu.h"
#include "cute_verification/sequence.h"

namespace {

void print_help(const char* program) {
  std::cout << "Usage: " << program
            << " --case PATH [--coverage-file PATH]\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string case_path;
  std::string coverage_file;
  const option options[] = {{"case", required_argument, nullptr, 'c'},
                            {"coverage-file", required_argument, nullptr, 'o'},
                            {"help", no_argument, nullptr, 'h'},
                            {nullptr, 0, nullptr, 0}};
  while (true) {
    const int value = getopt_long(argc, argv, "c:o:h", options, nullptr);
    if (value == -1) break;
    if (value == 'c') {
      case_path = optarg;
    } else if (value == 'o') {
      coverage_file = optarg;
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
    cute::verification::EmuConfig config;
    config.coverage_file = coverage_file;
    cute::verification::CuteEmu emu(config);
    for (const auto& expectation : sequence.memory_expect) {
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
              << " operations in " << result.cycle_count << " cycles\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
  }
  return 0;
}
