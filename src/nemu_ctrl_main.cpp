#include <getopt.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "cute_verification/cute_emu.h"
#include "cute_verification/nemu_ctrl_model.h"
#include "cute_verification/nemu_ctrl_runner.h"

namespace {

void usage(const char* argv0) {
  std::cerr
      << "usage: " << argv0
      << " --nemu-ctrl PATH --workload PATH [--load-addr ADDR]\n"
      << "                 [--command-timeout N] [--release-timeout N]\n"
      << "                 [--log PATH]\n";
}

bool parse_u64(const char* text, uint64_t* out) {
  if (text == nullptr || *text == '\0') return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long long value = std::strtoull(text, &end, 0);
  if (errno == ERANGE || end == text || *end != '\0') return false;
  *out = static_cast<uint64_t>(value);
  return true;
}

bool read_file(const std::string& path, std::vector<uint8_t>* bytes,
               std::string* error) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    *error = "failed to open workload: " + path;
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size < 0) {
    *error = "failed to size workload: " + path;
    return false;
  }
  input.seekg(0, std::ios::beg);
  bytes->resize(static_cast<size_t>(size));
  if (size > 0) {
    input.read(reinterpret_cast<char*>(bytes->data()), size);
    if (!input) {
      *error = "failed to read workload: " + path;
      return false;
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  cute::verification::NemuCtrlRunConfig config;
  std::string workload_path;

  static const option kOptions[] = {
      {"nemu-ctrl", required_argument, nullptr, 'c'},
      {"workload", required_argument, nullptr, 'w'},
      {"load-addr", required_argument, nullptr, 'a'},
      {"command-timeout", required_argument, nullptr, 't'},
      {"release-timeout", required_argument, nullptr, 'r'},
      {"log", required_argument, nullptr, 'l'},
      {"help", no_argument, nullptr, 'h'},
      {nullptr, 0, nullptr, 0},
  };

  int opt = 0;
  while ((opt = getopt_long(argc, argv, "c:w:a:t:r:l:h", kOptions, nullptr)) !=
         -1) {
    switch (opt) {
      case 'c':
        config.library_path = optarg;
        break;
      case 'w':
        workload_path = optarg;
        break;
      case 'a':
        if (!parse_u64(optarg, &config.load_addr)) {
          std::cerr << "invalid --load-addr\n";
          return 2;
        }
        break;
      case 't':
        if (!parse_u64(optarg, &config.command_timeout)) {
          std::cerr << "invalid --command-timeout\n";
          return 2;
        }
        break;
      case 'r':
        if (!parse_u64(optarg, &config.release_timeout)) {
          std::cerr << "invalid --release-timeout\n";
          return 2;
        }
        break;
      case 'l':
        config.log_path = optarg;
        break;
      case 'h':
        usage(argv[0]);
        return 0;
      default:
        usage(argv[0]);
        return 2;
    }
  }

  if (config.library_path.empty() || workload_path.empty()) {
    usage(argv[0]);
    return 2;
  }
  if (config.load_addr !=
      cute::verification::NemuCtrlModel::kDefaultLoadAddr) {
    std::cerr << "warning: load-addr 0x" << std::hex << config.load_addr
              << std::dec
              << " differs from RESET_VECTOR 0x80000000; PC still starts at "
                 "RESET_VECTOR\n";
  }

  std::string error;
  if (!read_file(workload_path, &config.image, &error)) {
    std::cerr << error << '\n';
    return 2;
  }

  cute::verification::NemuCtrlModel model;
  if (!model.open(config.library_path, &error)) {
    std::cerr << error << '\n';
    return 2;
  }

  cute::verification::EmuConfig emu_config;
  emu_config.max_cycles = 1000000;
  cute::verification::CuteEmu emu(emu_config);
  const cute::verification::NemuCtrlRunResult result =
      cute::verification::run_nemu_ctrl(emu, model, config);

  if (!result.passed) {
    std::cerr << "nemu-ctrl: " << result.message << '\n';
    return 1;
  }

  std::cout << "nemu-ctrl: ok; accepted " << result.accepted_operations
            << " AMU ops in " << result.cycle_count
            << " cycles; release_mask 0x" << std::hex << result.release_mask
            << std::dec << '\n';
  return 0;
}
