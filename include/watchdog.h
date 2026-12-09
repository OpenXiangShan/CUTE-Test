#pragma once

// General deadlock watchdog (学长指示①: "N 拍没有微操作完成" as a general
// assertion, not per-bug checks).  Header-only and pure C++11 on purpose:
// the same header is compiled into all three runners (Verilator
// SequenceExecutor, VCS TestTop DPI, VCS L2 DPI) without touching any build
// list, and stays inside the remote VCS host's gcc 4.8 / -std=c++11 subset
// (see optional.h for the same constraint).
//
// Idea: every cycle each runner feeds a "milestone stamp" -- the sum of
// monotonically increasing counters of *completion-class* events only
// (commands accepted, mrelease pulses, responses delivered to the DUT, write
// beats, CompAcks).  Request-side churn (tx_req fires, TileLink A fires) is
// deliberately NOT a milestone: a livelock that keeps issuing requests while
// nothing completes (the PR#8 RequestBuffer shape) must still trip the
// watchdog.  If the stamp is unchanged for `limit` consecutive cycles the
// DUT is considered deadlocked and the runner reports with the standard
// signature so tooling can grep for it.
//
// Known limit (by design): a livelock whose *memory transactions* keep
// completing while the task itself never advances will NOT trip this
// watchdog; that failure class is the reference-model/data-check job
// (NEMU RM), not a liveness heuristic.  The completion timeout remains the
// backstop in any case.
//
// Calibration: the default limit must exceed the longest legitimate quiet
// window.  A single op's pure compute phase (operands already in the register
// file, no CHI traffic) is ~2-3k cycles for the largest mma (128x128x128),
// hence a floor of 8192 with >2.5x margin.  But a *chain* of already-accepted
// ops computes with no boundary-port milestones for ops x per-op-compute:
// coverage_task_window_pressure (16 chained mmas + fence, all accepted by
// cycle 1563) is legitimately quiet for ~15.5k cycles and PASSES.  So the
// limit scales with the accepted-op backlog: limit = max(floor, 4096 x ops)
// (4096 = per-op budget with ~1.6x margin over the measured per-op max).
// Runners report the backlog via note_backlog() whenever an accept lands.
// A side effect: for large op counts the completion timeout fires before the
// watchdog -- acceptable, the two are independent layers and the timeout
// already scales with case size.  `CUTE_WATCHDOG_CYCLES` overrides the floor
// (0 disables, restoring pre-watchdog behaviour byte-for-byte).  Runners
// print the largest observed quiet gap on success so the floor can be
// re-calibrated against new case shapes.

#include <cstdint>
#include <cstdlib>

// Nested-namespace syntax (namespace cute::verification) is C++17; the
// remote VCS host compiles the DPI runners with gcc 4.8, so use the
// C++11 nested form (same as chi_sn_core.h).
namespace cute {
namespace verification {

class ProgressWatchdog {
 public:
  static const uint64_t kDefaultLimit = 8192;
  // Legitimate quiet budget per accepted-but-unreleased op (see header
  // comment: largest single-op compute is ~2-3k cycles).
  static const uint64_t kPerOpBudget = 4096;

  // Grep-able failure signature shared by all three runners.
  static const char* signature() { return "watchdog: no progress for"; }

  static uint64_t default_limit_from_env() {
    const char* raw = std::getenv("CUTE_WATCHDOG_CYCLES");
    if (raw == nullptr) return kDefaultLimit;
    const long long parsed = std::atoll(raw);
    if (parsed < 0) return kDefaultLimit;
    return static_cast<uint64_t>(parsed);  // "0" disables
  }

  void configure(uint64_t limit) {
    base_limit_ = limit;
    limit_ = limit;
  }
  uint64_t limit() const { return limit_; }
  bool enabled() const { return base_limit_ != 0; }

  // Called by runners as ops are accepted: each op still in flight may
  // legitimately occupy the backend for up to kPerOpBudget quiet cycles, so
  // the trip threshold grows with the backlog.  Monotonic in ops.
  void note_backlog(uint64_t accepted_ops) {
    if (!enabled()) return;
    const uint64_t scaled = kPerOpBudget * accepted_ops;
    if (scaled > limit_) limit_ = scaled;
  }

  // Arm with the current stamp as baseline so pre-arm history is not
  // misread as progress on the first tick.  Resets the limit to the floor:
  // note_backlog() is monotonic, so a reused watchdog must not inherit the
  // previous run's scaled limit.
  void arm(uint64_t cycle, uint64_t baseline_stamp) {
    if (!enabled()) return;
    armed_ = true;
    tripped_ = false;
    limit_ = base_limit_;
    last_stamp_ = baseline_stamp;
    quiet_ = 0;
    last_progress_cycle_ = cycle;
    max_quiet_ = 0;
  }

  void disarm() { armed_ = false; }
  bool armed() const { return armed_; }

  // Sticky once tripped; the runner picks it up on its own error path.
  bool tripped() const { return tripped_; }

  void set_phase(const char* phase) { phase_ = phase; }
  const char* phase() const { return phase_; }

  // Called once per DUT cycle by the runner (no-op while disarmed).
  void tick(uint64_t cycle, uint64_t milestone_stamp) {
    if (!armed_) return;
    if (milestone_stamp != last_stamp_) {
      last_stamp_ = milestone_stamp;
      if (quiet_ > max_quiet_) max_quiet_ = quiet_;
      quiet_ = 0;
      last_progress_cycle_ = cycle;
      return;
    }
    if (++quiet_ >= limit_) tripped_ = true;
  }

  uint64_t quiet_cycles() const { return quiet_; }
  uint64_t last_progress_cycle() const { return last_progress_cycle_; }
  // Largest legitimate quiet gap observed since arm(); printed on success
  // for calibration.
  uint64_t max_quiet_cycles() const { return max_quiet_; }

 private:
  uint64_t base_limit_ = 0;
  uint64_t limit_ = 0;
  bool armed_ = false;
  bool tripped_ = false;
  uint64_t last_stamp_ = 0;
  uint64_t quiet_ = 0;
  uint64_t last_progress_cycle_ = 0;
  uint64_t max_quiet_ = 0;
  const char* phase_ = "";
};

}  // namespace verification
}  // namespace cute
