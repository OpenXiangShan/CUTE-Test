#include <getopt.h>

#include <cstdlib>
#include <iostream>
#include <stdexcept>

#include "cute_verification/cute_emu.h"

namespace {

void print_help(const char* program) {
  std::cout << "Usage: " << program << " [options]\n"
            << "  -c, --cycles N       run N cycles (default 100000)\n"
            << "  -s, --seed N         set random seed (default 1)\n"
            << "  -b, --wave-begin N   begin VCD at cycle N\n"
            << "  -e, --wave-end N     end VCD at cycle N\n"
            << "  -w, --wave-file PATH VCD output path (default cute.vcd)\n"
            << "  -o, --coverage-file PATH coverage output (default coverage.dat)\n"
            << "  -h, --help            show this help\n";
}

uint64_t parse_u64(const char* value) {
  char* end = nullptr;
  const auto parsed = std::strtoull(value, &end, 0);
  if (end == value || *end != '\0') {
    throw std::invalid_argument(std::string("invalid integer: ") + value);
  }
  return parsed;
}

}  // namespace

int main(int argc, char** argv) {
  cute::verification::EmuConfig config;
  config.coverage_file = "coverage.dat";
  const option options[] = {{"cycles", required_argument, nullptr, 'c'},
                            {"seed", required_argument, nullptr, 's'},
                            {"wave-begin", required_argument, nullptr, 'b'},
                            {"wave-end", required_argument, nullptr, 'e'},
                            {"wave-file", required_argument, nullptr, 'w'},
                            {"coverage-file", required_argument, nullptr, 'o'},
                            {"help", no_argument, nullptr, 'h'},
                            {nullptr, 0, nullptr, 0}};
  try {
    while (true) {
      const int value = getopt_long(argc, argv, "c:s:b:e:w:o:h", options, nullptr);
      if (value == -1) break;
      switch (value) {
        case 'c': config.max_cycles = parse_u64(optarg); break;
        case 's': config.seed = parse_u64(optarg); break;
        case 'b': config.wave_begin = parse_u64(optarg); break;
        case 'e': config.wave_end = parse_u64(optarg); break;
        case 'w': config.wave_file = optarg; break;
        case 'o': config.coverage_file = optarg; break;
        case 'h': print_help(argv[0]); return 0;
        default: print_help(argv[0]); return 2;
      }
    }

    cute::verification::CuteEmu emu(config);
    emu.reset();
    emu.run(config.max_cycles);
    if (!emu.error().empty()) {
      std::cerr << "CUTE simulation failed at cycle " << emu.cycle_count()
                << ": " << emu.error() << '\n';
      return 1;
    }
    const auto report = emu.check_results();
    if (!report.passed) {
      std::cerr << "CUTE scoreboard failed:\n" << report.message;
      return 1;
    }
    if (cute::verification::CuteEmu::coverage_enabled()) {
      emu.write_coverage(config.coverage_file);
    }
    std::cout << "CUTE simulation completed: " << emu.cycle_count()
              << " cycles\n";
  } catch (const std::exception& error) {
    std::cerr << "CUTE simulation error: " << error.what() << '\n';
    return 2;
  }
  return 0;
}
