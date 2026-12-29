#include "sequence.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

#include "cute_emu.h"
#include "sequence_releases.h"

namespace cute::verification {
namespace {

// Debug instrumentation: set CUTE_DEBUG_SEQ=1 in the environment to print a
// per-event timeline (op send/accept, task_busy transitions, mrelease pulses,
// release-mask accumulation) during SequenceExecutor::run. Off by default so
// normal ctest runs are unaffected.
bool dbg_seq_on() {
  static const bool on = (std::getenv("CUTE_DEBUG_SEQ") != nullptr);
  return on;
}

// Completion-class milestone stamp for the progress watchdog: accepted amu
// commands, mrelease pulses and memory-side completions (see watchdog.h for
// why request-side churn is excluded).
uint64_t milestone_stamp(CuteEmu& emu) {
  return emu.agent().accepted_ctrl_count()
       + emu.agent().mrelease_pulse_count()
       + emu.memory().milestone_stamp();
}

std::string watchdog_message(CuteEmu& emu, uint32_t release_mask) {
  const ProgressWatchdog& watchdog = emu.watchdog();
  std::ostringstream message;
  message << ProgressWatchdog::signature() << " "
          << watchdog.limit() << " cycles (last progress at cycle "
          << watchdog.last_progress_cycle() << ", phase " << watchdog.phase()
          << "), ops accepted " << emu.agent().accepted_ctrl_count()
          << ", task_busy " << std::boolalpha << emu.agent().task_busy()
          << std::noboolalpha << ", release_mask 0x" << std::hex
          << release_mask;
  const std::string outstanding = emu.memory().outstanding_summary();
  if (!outstanding.empty()) message << " [" << outstanding << ']';
  return message.str();
}

}  // namespace

SequenceResult SequenceExecutor::run(CuteEmu& emu, const Sequence& sequence) const {
  SequenceResult result;
  SequenceReleases releases;
  emu.memory().set_matrix_read_responses(true);
  emu.memory().set_response_latency(sequence.memory_response_latency);
  emu.memory().set_response_source_delay(sequence.memory_response_source_delay);
  for (const auto& initializer : sequence.memory_init) {
    emu.memory().load(initializer.address, initializer.bytes);
  }

  emu.reset();
  uint32_t logical_mask = 0;
  const auto advance = [&](const AmuCtrl* issuing = nullptr) {
    auto& agent = emu.agent();
    const auto pulses = agent.mrelease_pulse_count();
    emu.cycle();
    if (issuing && !agent.has_pending_amu_ctrl()) releases.accept(*issuing);
    if (agent.mrelease_pulse_count() != pulses) releases.observe(agent.last_mrelease_mask());
    const uint32_t preview = agent.mrelease_valid() ? agent.mrelease_mask() : 0;
    result.release_mask |= agent.observed_mrelease_mask() | preview;
    logical_mask = releases.logical_mask(preview);
  };
  // The emu may be reused across runs (unit tests); a fresh run starts
  // unarmed and is armed once the first command is on its way.
  emu.watchdog().disarm();
  bool task_busy_seen = emu.agent().task_busy();
  for (size_t index = 0; index < sequence.operations.size(); ++index) {
    const auto& operation = sequence.operations[index];
    const std::string step = operation.label.empty()
                                 ? "operation " + std::to_string(index)
                                 : "operation " + std::to_string(index) + " ('" + operation.label + "')";
    if (operation.kind == SequenceOperationKind::kRelease && operation.release.sync_read > 31) {
      result.passed = false;
      result.message = step + ": sync_read exceeds the v1 range 0..31";
      return result;
    }
    const AmuCtrl command = operation.encode();
    if (!emu.agent().send_amu_ctrl(SequenceReleases::map_command(command))) {
      result.passed = false;
      result.message = step + " could not be queued at cycle " + std::to_string(emu.cycle_count());
      result.cycle_count = emu.cycle_count();
      return result;
    }
    if (index == 0) {
      emu.watchdog().arm(emu.cycle_count(), milestone_stamp(emu));
      emu.watchdog().set_phase("issue");
    }
    if (dbg_seq_on()) {
      std::cerr << "[seq-dbg] cycle " << emu.cycle_count()
                << " SEND op#" << index << " '" << operation.label << "'\n";
    }

    bool accepted = false;
    for (uint64_t cycle = 0; cycle < sequence.command_timeout; ++cycle) {
      if (!emu.agent().has_pending_amu_ctrl()) {
        accepted = true;
        break;
      }
      advance(&command);
      task_busy_seen = task_busy_seen || emu.agent().task_busy();
      if (!emu.error().empty()) {
        result.passed = false;
        result.message = step + " failed at cycle " + std::to_string(emu.cycle_count()) + ": " + emu.error();
        result.cycle_count = emu.cycle_count();
        return result;
      }
      if (emu.watchdog().tripped()) {
        result.passed = false;
        result.message = watchdog_message(emu, result.release_mask);
        result.cycle_count = emu.cycle_count();
        return result;
      }
    }
    accepted = accepted || !emu.agent().has_pending_amu_ctrl();
    if (!accepted) {
      result.passed = false;
      result.message = step + " was not accepted within " +
                       std::to_string(sequence.command_timeout) + " cycles (cycle " +
                       std::to_string(emu.cycle_count()) + ")";
      result.cycle_count = emu.cycle_count();
      return result;
    }
    ++result.accepted_operations;
    // Each accepted op legitimately buys up to kPerOpBudget quiet cycles of
    // backend compute; keep the trip threshold ahead of that (see watchdog.h).
    emu.watchdog().note_backlog(result.accepted_operations);
    if (dbg_seq_on()) {
      std::cerr << "[seq-dbg] cycle " << emu.cycle_count()
                << " ACCEPTED op#" << index << " '" << operation.label << "'\n";
    }
  }

  if (sequence.completion) {
    const auto& completion = *sequence.completion;
    emu.watchdog().set_phase("completion");
    task_busy_seen = task_busy_seen || !completion.task_idle;
    bool completed = false;
    if (dbg_seq_on()) {
      std::cerr << "[seq-dbg] completion wait: want_mask=0x" << std::hex
                << completion.release_mask << std::dec
                << " timeout=" << completion.timeout
                << " task_idle_req=" << completion.task_idle << "\n";
    }
    bool dbg_prev_busy = emu.agent().task_busy();
    uint32_t dbg_prev_mask = logical_mask;
    uint64_t dbg_last_print = emu.cycle_count();
    for (uint64_t cycle = 0; !completed && cycle < completion.timeout; ++cycle) {
      advance();
      if (!emu.error().empty()) {
        result.passed = false;
        result.message = "completion wait failed at cycle " +
                         std::to_string(emu.cycle_count()) + ": " + emu.error();
        result.cycle_count = emu.cycle_count();
        return result;
      }
      if (emu.watchdog().tripped()) {
        result.passed = false;
        result.message = watchdog_message(emu, result.release_mask);
        result.cycle_count = emu.cycle_count();
        return result;
      }
      task_busy_seen = task_busy_seen || emu.agent().task_busy();
      if (dbg_seq_on()) {
        const bool cur_busy = emu.agent().task_busy();
        const bool cur_mrel = emu.agent().mrelease_valid();
        if (cur_busy != dbg_prev_busy || cur_mrel ||
            logical_mask != dbg_prev_mask ||
            (emu.cycle_count() - dbg_last_print) >= 1000) {
          std::cerr << "[seq-dbg]   cycle " << emu.cycle_count()
                    << " task_busy=" << cur_busy
                    << " mrelease_valid=" << cur_mrel
                    << " observed=0x" << std::hex << logical_mask
                    << " physical=0x" << result.release_mask << std::dec
                    << " want=0x" << std::hex << completion.release_mask << std::dec << "\n";
          dbg_prev_busy = cur_busy;
          dbg_prev_mask = logical_mask;
          dbg_last_print = emu.cycle_count();
        }
      }
      const bool release_seen = (logical_mask & completion.release_mask) ==
                                completion.release_mask;
      const bool task_idle = !completion.task_idle ||
                             (task_busy_seen && !emu.agent().task_busy());
      completed = release_seen && task_idle;
    }
    if (!completed) {
      std::ostringstream message;
      message << "completion condition for release mask 0x" << std::hex
              << completion.release_mask << " was not satisfied within " << std::dec
              << completion.timeout
              << " cycles (observed 0x" << std::hex << logical_mask
              << ", physical 0x" << result.release_mask
              << ", task busy seen " << std::boolalpha << task_busy_seen
              << ", task busy now " << emu.agent().task_busy() << ')';
      const std::string outstanding = emu.memory().outstanding_summary();
      if (!outstanding.empty()) message << " [" << outstanding << ']';
      result.passed = false;
      result.message = message.str();
      result.cycle_count = emu.cycle_count();
      return result;
    }
    // Completion satisfied: the drain window that follows is expected to be
    // quiet, so stop watching instead of flagging it as a deadlock.
    emu.watchdog().disarm();
  }

  // Sequences without a completion block stay armed through drain; drain is
  // part of their observation window, not expected silence.
  if (emu.watchdog().armed()) emu.watchdog().set_phase("drain");
  for (uint64_t cycle = 0; cycle < sequence.drain_cycles; ++cycle) {
    advance();
    if (!emu.error().empty()) {
      result.passed = false;
      result.message = "drain failed at cycle " + std::to_string(emu.cycle_count()) + ": " + emu.error();
      result.cycle_count = emu.cycle_count();
      return result;
    }
    if (emu.watchdog().tripped()) {
      result.passed = false;
      result.message = watchdog_message(emu, result.release_mask);
      result.cycle_count = emu.cycle_count();
      return result;
    }
  }

  if (sequence.expect_release_mask &&
      (logical_mask & *sequence.expect_release_mask) != *sequence.expect_release_mask) {
    std::ostringstream message;
    message << "release mask mismatch at cycle " << emu.cycle_count() << ": expected bits 0x"
            << std::hex << *sequence.expect_release_mask << ", observed 0x" << logical_mask
            << ", physical 0x" << result.release_mask;
    result.passed = false;
    result.message = message.str();
  }
  if (emu.watchdog().enabled() && !emu.watchdog().tripped()) {
    // Calibration hook (see watchdog.h): largest quiet gap between
    // completion-class milestones; quiet_ holds the trailing gap after
    // disarm.  Healthy cases must stay well under the limit.
    uint64_t max_gap = emu.watchdog().max_quiet_cycles();
    if (emu.watchdog().quiet_cycles() > max_gap) {
      max_gap = emu.watchdog().quiet_cycles();
    }
    std::cerr << "watchdog: max quiet gap " << max_gap
              << " cycles (limit " << emu.watchdog().limit() << ")\n";
  }
  result.cycle_count = emu.cycle_count();
  return result;
}

}  // namespace cute::verification
