#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cute_emu.h"
#include "nemu_ctrl_model.h"

namespace cute {
namespace verification {

struct NemuCtrlRunConfig {
  std::string library_path;
  std::vector<uint8_t> image;
  uint64_t load_addr = NemuCtrlModel::kDefaultLoadAddr;
  // A long AME sequence can legitimately keep AmuCtrl backpressured for
  // several hundred DUT cycles while earlier operations drain.
  uint64_t command_timeout = 4096;
  uint64_t release_timeout = 10000;
  uint64_t max_exec_quanta = 100000;
  // Optional JSON Lines diagnostic log. Empty keeps the legacy stderr-only
  // behavior.
  std::string log_path;
};

struct NemuCtrlRunResult {
  bool passed = false;
  std::string message;
  uint64_t cycle_count = 0;
  uint64_t accepted_operations = 0;
  uint32_t release_mask = 0;
  int nemu_status = 1;
};

// Drive DUT stimulus from a SHARE_CTRL NEMU guest until clean halt.
NemuCtrlRunResult run_nemu_ctrl(CuteEmu& emu, NemuCtrlModel& model,
                                const NemuCtrlRunConfig& config);

}  // namespace verification
}  // namespace cute
