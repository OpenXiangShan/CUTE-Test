#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include CUTE_MODEL_HEADER
#include "cute_verification/cute_emu.h"

namespace cute::verification {
namespace {
using Test = std::pair<const char*, std::function<bool()>>;

bool memory_basics() {
  CuteEmu emu;
  if (emu.memory().read(0x10, 2) != std::vector<uint8_t>{0, 0}) return false;
  emu.memory().load(0x10, {1, 2, 3});
  emu.memory().store(0x11, {9});
  return emu.memory().read(0x10, 3) == std::vector<uint8_t>{1, 9, 3};
}

bool memory_clear() {
  CuteEmu emu;
  emu.memory().load(0x20, {1, 2, 3, 4});
  emu.memory().clear();
  return emu.memory().read(0x20, 4) == std::vector<uint8_t>(4, 0);
}

bool scoreboard_paths() {
  CuteEmu emu;
  emu.memory().load(0x30, {0xaa});
  emu.scoreboard().expect_memory(0x30, {0xaa});
  if (!emu.check_results().passed) return false;
  emu.scoreboard().clear();
  emu.scoreboard().add_checker([](const MemoryReader&) {
    return ScoreboardReport{false, "self-test mismatch"};
  });
  return !emu.check_results().passed;
}

bool tilelink_get() {
  CuteEmu emu;
  emu.memory().load(0x40, {0x78, 0x56, 0x34, 0x12});
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 4;
  dut.slave_port_0_0_a_bits_source = 3;
  dut.slave_port_0_0_a_bits_address = 0x40;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  emu.memory().drive_inputs();
  return dut.slave_port_0_0_d_valid &&
         dut.slave_port_0_0_d_bits_opcode == 1 &&
         dut.slave_port_0_0_d_bits_data[0] == 0x12345678u;
}

bool tilelink_puts() {
  CuteEmu emu;
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 1;
  dut.slave_port_0_0_a_bits_address = 0x50;
  dut.slave_port_0_0_a_bits_mask = 0x3;
  dut.slave_port_0_0_a_bits_data[0] = 0x44332211u;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  return emu.memory().read(0x50, 4) == std::vector<uint8_t>{0x11, 0x22, 0, 0};
}

bool unsupported_tilelink() {
  CuteEmu emu;
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 6;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  return !emu.memory().last_error().empty();
}

bool agent_queues() {
  CuteEmu emu;
  AmuCtrl command;
  if (!emu.agent().send_amu_ctrl(command)) return false;
  if (emu.agent().send_amu_ctrl(command)) return false;
  emu.agent().reset_inputs();
  if (emu.agent().has_pending_amu_ctrl()) return false;
  MatrixData data;
  if (!emu.agent().provide_matrix_data(data)) return false;
  if (emu.agent().provide_matrix_data(data)) return false;
  emu.agent().reset_inputs();
  return !emu.agent().has_pending_matrix_data();
}

bool control_encodings() {
  CuteEmu emu;
  emu.reset();
  AmuCtrl command;
  command.op = 0;
  command.data[0] = 1;
  if (!emu.agent().send_amu_ctrl(command) ||
      !emu.run_until([&] { return !emu.agent().has_pending_amu_ctrl(); }, 32)) {
    return false;
  }
  return emu.error().empty();
}

bool reset_and_cycles() {
  CuteEmu emu;
  emu.reset(2);
  emu.reset(3);
  if (emu.cycle_count() != 5) return false;
  emu.run(4);
  return emu.cycle_count() == 9 && emu.run_until([] { return true; }, 10);
}

}  // namespace
}  // namespace cute::verification

int main() {
  using namespace cute::verification;
  const std::vector<Test> tests = {
      {"memory_basics", memory_basics},
      {"memory_clear", memory_clear},
      {"scoreboard_paths", scoreboard_paths},
      {"tilelink_get", tilelink_get},
      {"tilelink_puts", tilelink_puts},
      {"unsupported_tilelink", unsupported_tilelink},
      {"agent_queues", agent_queues},
      {"control_encodings", control_encodings},
      {"reset_and_cycles", reset_and_cycles},
  };
  unsigned failures = 0;
  for (const auto& test : tests) {
    const bool passed = test.second();
    std::cout << (passed ? "[PASS] " : "[FAIL] ") << test.first << '\n';
    failures += passed ? 0 : 1;
  }
  std::cout << tests.size() - failures << '/' << tests.size()
            << " self-tests passed\n";
  return failures == 0 ? 0 : 1;
}
