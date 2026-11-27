#include "cute_verification/nemu_ctrl_runner.h"

#include <iostream>
#include <sstream>
#include <utility>

#include "cute_verification/nemu_ctrl_memory.h"
#include "cute_verification/nemu_ctrl_pack.h"

namespace cute {
namespace verification {
namespace {

constexpr const char* kNemuCtrlColor = "\033[1;36m";
constexpr const char* kColorReset = "\033[0m";

const char* amu_op_name(uint8_t op) {
  switch (op) {
    case 0:
      return "mma";
    case 1:
      return "lsu";
    case 2:
      return "release";
    case 3:
      return "mzero";
    default:
      return "unknown";
  }
}

void log_amu_dispatch(uint64_t cycle, uint64_t index, const NemuCtrlEvent& event) {
  std::ostringstream line;
  line << "[nemu-ctrl] cyc " << cycle << " #" << index << " "
       << amu_op_name(event.op) << "(op=" << unsigned(event.op) << ")"
       << " pc=0x" << std::hex << event.pc << std::dec;
  switch (event.op) {
    case 0:
      line << " md=" << unsigned(event.md) << " ms1=" << unsigned(event.ms1)
           << " ms2=" << unsigned(event.ms2) << " m=" << event.mtilem
           << " n=" << event.mtilen << " k=" << event.mtilek
           << " typed=" << unsigned(event.typed)
           << " types1=" << unsigned(event.types1)
           << " types2=" << unsigned(event.types2)
           << " isfp=" << unsigned(event.isfp) << " sat=" << unsigned(event.sat)
           << " rm=" << unsigned(event.rm);
      break;
    case 1:
      line << " md=" << unsigned(event.md)
           << " store=" << unsigned(event.sat)
           << " transpose=" << unsigned(event.isfp)
           << " targetA=" << unsigned(event.types2)
           << " targetAcc=" << unsigned(event.types1)
           << " ew=" << unsigned(event.typed) << " rows=" << event.mtilem
           << " cols=" << event.mtilen << " addr=0x" << std::hex << event.base
           << " stride=0x" << event.stride << std::dec;
      break;
    case 2:
      line << " tok=" << unsigned(event.mtilem & 0x1fu);
      break;
    case 3:
      line << " md=" << unsigned(event.md);
      break;
    default:
      break;
  }
  std::cerr << kNemuCtrlColor << line.str() << kColorReset << '\n';
}

uint32_t capture_release(CuteEmu& emu) {
  uint32_t mask = emu.agent().observed_mrelease_mask();
  if (emu.agent().mrelease_valid()) mask |= emu.agent().mrelease_mask();
  return mask;
}

uint64_t milestone_stamp(CuteEmu& emu) {
  return emu.agent().accepted_ctrl_count() + emu.agent().mrelease_pulse_count() +
         emu.memory().milestone_stamp();
}

bool sync_nemu_load_memory(CuteEmu& emu, NemuCtrlModel& model,
                           const NemuCtrlEvent& event, std::string* error) {
  std::vector<NemuCtrlMemoryRow> rows;
  if (!snapshot_nemu_load_memory(model, event, &rows, error)) return false;
  for (const auto& row : rows) {
    emu.memory().load(row.address, row.bytes);
  }
  return true;
}

bool wait_amu_accept(CuteEmu& emu, uint64_t timeout, uint32_t* release_mask,
                     std::string* error) {
  for (uint64_t cycle = 0; cycle < timeout; ++cycle) {
    *release_mask |= capture_release(emu);
    if (!emu.agent().has_pending_amu_ctrl()) return true;
    emu.cycle();
    *release_mask |= capture_release(emu);
    if (!emu.error().empty()) {
      *error = emu.error();
      return false;
    }
    if (emu.watchdog().tripped()) {
      std::ostringstream message;
      message << ProgressWatchdog::signature() << " while waiting for AMU accept";
      *error = message.str();
      return false;
    }
  }
  if (!emu.agent().has_pending_amu_ctrl()) return true;
  *error = "AMU command was not accepted within timeout";
  return false;
}

bool wait_release_bit(CuteEmu& emu, uint8_t tok, uint64_t timeout,
                      uint64_t pulse_start, uint32_t* release_mask,
                      std::string* error) {
  const uint32_t bit = 1u << (tok & 31u);
  for (uint64_t cycle = 0; cycle < timeout; ++cycle) {
    *release_mask |= capture_release(emu);
    if (emu.agent().mrelease_pulse_count() > pulse_start &&
        (emu.agent().last_mrelease_mask() & bit) != 0) {
      return true;
    }
    emu.cycle();
    *release_mask |= capture_release(emu);
    if (emu.agent().mrelease_pulse_count() > pulse_start &&
        (emu.agent().last_mrelease_mask() & bit) != 0) {
      return true;
    }
    if (!emu.error().empty()) {
      *error = emu.error();
      return false;
    }
    if (emu.watchdog().tripped()) {
      std::ostringstream message;
      message << ProgressWatchdog::signature()
              << " while waiting for DUT mrelease bit " << unsigned(tok);
      *error = message.str();
      return false;
    }
  }
  *release_mask |= capture_release(emu);
  if (emu.agent().mrelease_pulse_count() > pulse_start &&
      (emu.agent().last_mrelease_mask() & bit) != 0) {
    return true;
  }
  std::ostringstream message;
  message << "DUT mrelease bit " << unsigned(tok)
          << " was not observed within timeout (mask 0x" << std::hex
          << *release_mask << ")";
  *error = message.str();
  return false;
}

}  // namespace

NemuCtrlRunResult run_nemu_ctrl(CuteEmu& emu, NemuCtrlModel& model,
                                const NemuCtrlRunConfig& config) {
  NemuCtrlRunResult result;
  std::string error;

#if CUTE_TEST_WITH_L2
  (void)emu;
  (void)model;
  (void)config;
  result.message =
      "nemu-ctrl-run does not support TestTopWithL2 because NEMU memory "
      "updates are not coherent with L2; use CUTE_TEST_TOP=TestTop";
  return result;
#endif

  std::cerr << kNemuCtrlColor
            << "[nemu-ctrl] start Verilator drive: image_bytes="
            << config.image.size() << " load_addr=0x" << std::hex
            << config.load_addr << std::dec
            << " command_timeout=" << config.command_timeout
            << " release_timeout=" << config.release_timeout << kColorReset
            << '\n';

  emu.memory().set_matrix_read_responses(true);
  emu.memory().load(config.load_addr, config.image);
  emu.reset();
  emu.watchdog().disarm();
  std::vector<std::vector<NemuCtrlMemoryRow>> pending_stores;
  if (!model.initialize(&error)) {
    result.message = error;
    return result;
  }
  if (!model.load_image(config.load_addr, config.image, &error)) {
    result.message = error;
    return result;
  }

  auto check_stores = [&]() {
    for (const auto& rows : pending_stores) {
      if (!compare_nemu_memory_rows(model, rows, emu.memory(), &error)) {
        result.message = error;
        return false;
      }
    }
    pending_stores.clear();
    return true;
  };

  auto on_event = [&](const NemuCtrlEvent& event) {
    if (!result.message.empty()) return;

    // The preceding NEMU store has now returned from its callback and
    // written PMEM. Check before another AMU command can overwrite it.
    if (!check_stores()) return;

    log_amu_dispatch(emu.cycle_count(), result.accepted_operations, event);

    if (!sync_nemu_load_memory(emu, model, event, &error)) {
      result.message = error;
      return;
    }

    AmuCtrl command;
    if (!pack_nemu_ctrl_event(event, &command, &error)) {
      result.message = error;
      return;
    }
    if (event.op == 1 && event.sat != 0) {
      std::vector<NemuCtrlMemoryRow> rows;
      if (!describe_nemu_matrix_rows(event, &rows, &error)) {
        result.message = error;
        return;
      }
      pending_stores.push_back(std::move(rows));
    }
    const uint64_t pulse_start = emu.agent().mrelease_pulse_count();
    if (!emu.agent().send_amu_ctrl(command)) {
      result.message = "could not queue AMU command from NEMU callback";
      return;
    }
    // The watchdog covers this AME operation only.  Do not carry quiet time
    // across the gap between two callbacks or turn it into a run-wide timeout.
    emu.watchdog().arm(emu.cycle_count(), milestone_stamp(emu));
    emu.watchdog().set_phase("nemu-ctrl-issue");
    if (!wait_amu_accept(emu, config.command_timeout, &result.release_mask,
                         &error)) {
      result.message = error;
      return;
    }
    ++result.accepted_operations;

    if (event.op == 2) {
      const uint8_t tok = static_cast<uint8_t>(event.mtilem & 0x1fu);
      std::cerr << kNemuCtrlColor << "[nemu-ctrl] cyc " << emu.cycle_count()
                << " #"
                << (result.accepted_operations - 1)
                << " waiting for DUT mrelease tok=" << unsigned(tok)
                << kColorReset << '\n';
      emu.watchdog().set_phase("nemu-ctrl-release");
      if (!wait_release_bit(emu, tok, config.release_timeout, pulse_start,
                            &result.release_mask, &error)) {
        result.message = error;
        return;
      }
      if (!model.mtok_advance(tok, &error)) {
        result.message = error;
        return;
      }
      std::cerr << kNemuCtrlColor << "[nemu-ctrl] cyc " << emu.cycle_count()
                << " mrelease tok=" << unsigned(tok)
                << " observed; advanced NEMU token" << kColorReset << '\n';
    }
    if (event.op == 1 && event.sat != 0) {
      // Do not issue later work until this store has retired. Include the
      // ingress/decode pipeline before trusting the task-idle indication.
      emu.watchdog().set_phase("nemu-ctrl-store");
      bool completed = false;
      for (uint64_t tick = 0; tick < config.release_timeout; ++tick) {
        emu.cycle();
        result.release_mask |= capture_release(emu);
        if (!emu.error().empty() || emu.watchdog().tripped()) {
          result.message = emu.error().empty()
              ? "watchdog while waiting for matrix store" : emu.error();
          return;
        }
        if (tick >= 3 && !emu.agent().task_busy()) {
          completed = true;
          break;
        }
      }
      if (!completed) {
        result.message = "matrix store did not complete within timeout";
        return;
      }
    }
    emu.watchdog().disarm();
  };

  if (!model.register_amu_callback(on_event, &error)) {
    result.message = error;
    return result;
  }

  for (uint64_t quantum = 0; quantum < config.max_exec_quanta; ++quantum) {
    if (!result.message.empty()) {
      result.cycle_count = emu.cycle_count();
      result.nemu_status = model.status();
      return result;
    }
    if (!model.exec(&error)) {
      result.message = error;
      result.cycle_count = emu.cycle_count();
      result.nemu_status = model.status();
      return result;
    }
    result.nemu_status = model.status();
    if (!result.message.empty() || !check_stores()) {
      result.cycle_count = emu.cycle_count();
      return result;
    }
    if (result.nemu_status == NemuCtrlModel::kStatusHaltOk) {
      result.passed = result.message.empty();
      result.cycle_count = emu.cycle_count();
      if (result.passed && result.accepted_operations == 0) {
        result.passed = false;
        result.message = "NEMU halted without emitting any AMU control events";
      } else if (result.passed) {
        result.message = "ok";
      }
      std::cerr << kNemuCtrlColor << "[nemu-ctrl] NEMU halted status="
                << result.nemu_status
                << " after " << result.accepted_operations
                << " accepted AMU ops" << kColorReset << '\n';
      return result;
    }
    if (result.nemu_status != NemuCtrlModel::kStatusRunning) {
      result.cycle_count = emu.cycle_count();
      result.message = "NEMU ended with status " +
                       std::to_string(result.nemu_status);
      return result;
    }
    // Still waiting on macquire: keep cycling DUT in case progress is needed.
    emu.cycle();
    result.release_mask |= capture_release(emu);
    if (!emu.error().empty()) {
      result.message = emu.error();
      result.cycle_count = emu.cycle_count();
      return result;
    }
  }

  result.cycle_count = emu.cycle_count();
  result.nemu_status = model.status();
  result.message = "exceeded max NEMU exec quanta while status=" +
                   std::to_string(result.nemu_status);
  return result;
}

}  // namespace verification
}  // namespace cute
