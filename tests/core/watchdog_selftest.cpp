// Standalone self-test for ProgressWatchdog, with SequenceExecutor integration
// checks when the Verilator harness is available.
//
// Covers the pure-logic contract of include/watchdog.h
// (arm baseline, quiet accounting, backlog scaling, disarm/disable) plus an
// end-to-end pass through SequenceExecutor: a load whose responses never
// arrive must trip the watchdog with the grep signature long before the
// completion timeout, and with the watchdog disabled the old completion
// timeout message must come back unchanged.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "watchdog.h"

#ifdef CUTE_TEST_WATCHDOG_INTEGRATION
#include "cute_emu.h"
#include "sequence.h"
#endif

namespace {

int failures = 0;

void expect(bool condition, const std::string& what) {
  if (!condition) {
    std::printf("FAIL: %s\n", what.c_str());
    ++failures;
  } else {
    std::printf("ok:   %s\n", what.c_str());
  }
}

using cute::verification::ProgressWatchdog;

// Restores CUTE_WATCHDOG_CYCLES on scope exit so the env-override check
// cannot pollute the end-to-end cases below.
class EnvGuard {
 public:
  explicit EnvGuard(const char* name) : name_(name) {
    const char* value = std::getenv(name);
    if (value != nullptr) {
      value_ = value;
      was_set_ = true;
    }
  }
  ~EnvGuard() {
    if (was_set_) {
      setenv(name_, value_.c_str(), 1);
    } else {
      unsetenv(name_);
    }
  }

 private:
  const char* name_;
  std::string value_;
  bool was_set_ = false;
};

void pure_logic_checks() {
  {
    ProgressWatchdog watchdog;
    watchdog.configure(4);
    watchdog.arm(0, 10);
    for (uint64_t i = 0; i < 3; ++i) watchdog.tick(1 + i, 10);
    expect(!watchdog.tripped(), "quiet window: under limit not tripped");
    watchdog.tick(4, 10);
    expect(watchdog.tripped(), "quiet window: trips exactly at limit");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(8);
    watchdog.arm(0, 0);
    bool all_quiet = true;
    for (int round = 0; round < 5; ++round) {
      for (uint64_t i = 0; i < 7; ++i) watchdog.tick(i, 0);
      all_quiet = all_quiet && !watchdog.tripped();
      watchdog.tick(7, 1);  // completion-class milestone restarts quiet
    }
    expect(all_quiet, "progress: stamp change resets the quiet window");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(8);
    watchdog.arm(0, 42);
    watchdog.tick(1, 42);  // equal to the arm baseline: NOT progress
    expect(watchdog.quiet_cycles() == 1 && !watchdog.tripped(),
           "arm: baseline stamp is not fake progress");
    watchdog.arm(2, 42);  // re-arm clears trip + history (emu reuse)
    expect(!watchdog.tripped() && watchdog.quiet_cycles() == 0 &&
               watchdog.max_quiet_cycles() == 0,
           "arm: re-arm resets trip and quiet history");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(8);
    watchdog.arm(0, 0);
    for (uint64_t i = 0; i < 6; ++i) watchdog.tick(i, 0);
    watchdog.disarm();
    for (uint64_t i = 0; i < 100; ++i) watchdog.tick(i, 0);
    expect(!watchdog.tripped() && !watchdog.armed(),
           "disarm: frozen watchdog never trips");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(0);
    expect(!watchdog.enabled(), "disable: limit 0 means disabled");
    watchdog.arm(0, 0);
    for (uint64_t i = 0; i < 100; ++i) watchdog.tick(i, 0);
    expect(!watchdog.armed() && !watchdog.tripped(),
           "disable: arm and tick are no-ops");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(100);
    watchdog.arm(0, 0);
    for (uint64_t i = 0; i < 10; ++i) watchdog.tick(i, 0);  // interior gap 10
    watchdog.tick(10, 5);
    for (uint64_t i = 0; i < 3; ++i) watchdog.tick(11 + i, 5);
    watchdog.tick(14, 6);  // interior gap 3
    for (uint64_t i = 0; i < 20; ++i) watchdog.tick(15 + i, 6);  // trailing
    watchdog.disarm();
    expect(watchdog.max_quiet_cycles() == 10,
           "calibration: max_quiet tracks the largest interior gap");
    expect(watchdog.quiet_cycles() == 20,
           "calibration: trailing gap survives disarm");
  }
  {
    ProgressWatchdog watchdog;
    watchdog.configure(8192);
    watchdog.arm(0, 0);
    expect(watchdog.limit() == 8192, "backlog: floor after arm");
    watchdog.note_backlog(3);
    expect(watchdog.limit() == 3 * ProgressWatchdog::kPerOpBudget,
           "backlog: scaled by accepted ops");
    watchdog.note_backlog(2);
    expect(watchdog.limit() == 3 * ProgressWatchdog::kPerOpBudget,
           "backlog: monotonic, smaller backlog never lowers it");
    watchdog.note_backlog(10);
    expect(watchdog.limit() == 10 * ProgressWatchdog::kPerOpBudget,
           "backlog: grows with backlog");
    watchdog.arm(0, 0);
    expect(watchdog.limit() == 8192, "backlog: re-arm restores the floor");
  }
  {
    EnvGuard guard("CUTE_WATCHDOG_CYCLES");
    setenv("CUTE_WATCHDOG_CYCLES", "0", 1);
    expect(ProgressWatchdog::default_limit_from_env() == 0,
           "env: 0 parses as disabled");
    setenv("CUTE_WATCHDOG_CYCLES", "12345", 1);
    expect(ProgressWatchdog::default_limit_from_env() == 12345,
           "env: explicit limit parses");
    setenv("CUTE_WATCHDOG_CYCLES", "-1", 1);
    expect(ProgressWatchdog::default_limit_from_env() ==
               ProgressWatchdog::kDefaultLimit,
           "env: negative falls back to the default");
    unsetenv("CUTE_WATCHDOG_CYCLES");
    expect(ProgressWatchdog::default_limit_from_env() ==
               ProgressWatchdog::kDefaultLimit,
           "env: unset yields the default");
  }
}

#ifdef CUTE_TEST_WATCHDOG_INTEGRATION
// A load whose responses effectively never arrive (latency 1000000): the
// DUT keeps the load outstanding forever, so after the op accept no
// completion-class milestone ever fires.
cute::verification::Sequence stalled_load_sequence() {
  cute::verification::Sequence sequence;
  sequence.name = "watchdog-stalled-load";
  sequence.memory_response_latency = 1000000;
  sequence.operations.push_back(cute::verification::SequenceOperation::from_lsu(
      "stalled-load", cute::verification::LsuOperation{}));
  sequence.completion = cute::verification::SequenceCompletion{1u << 0, 20000};
  return sequence;
}

void sequence_executor_checks() {
  {
    cute::verification::CuteEmu emu;
    emu.watchdog().configure(64);
    const cute::verification::SequenceResult result =
        cute::verification::SequenceExecutor{}.run(emu,
                                                    stalled_load_sequence());
    const std::string& message = result.message;
    expect(!result.passed, "e2e: stalled load fails");
    expect(message.find(ProgressWatchdog::signature()) != std::string::npos,
           "e2e: failure carries the watchdog signature");
    expect(message.find("phase completion") != std::string::npos,
           "e2e: message names the phase");
    // Backlog scaling raises the 64 floor to one op budget; both are far
    // below the 20000-cycle completion timeout.
    expect(result.cycle_count < 10000,
           "e2e: trips well before the completion timeout");
  }
  {
    cute::verification::CuteEmu emu;
    emu.watchdog().configure(0);
    const cute::verification::SequenceResult result =
        cute::verification::SequenceExecutor{}.run(emu,
                                                    stalled_load_sequence());
    const std::string& message = result.message;
    expect(!result.passed, "e2e-disabled: stalled load still fails");
    expect(message.find(ProgressWatchdog::signature()) == std::string::npos,
           "e2e-disabled: no watchdog signature");
    expect(message.find("completion condition") != std::string::npos,
           "e2e-disabled: original completion timeout message");
  }
}
#endif

}  // namespace

int main() {
  pure_logic_checks();
#ifdef CUTE_TEST_WATCHDOG_INTEGRATION
  sequence_executor_checks();
#endif

  if (failures == 0) {
    std::printf("watchdog_selftest: ALL PASSED\n");
    return 0;
  }
  std::printf("watchdog_selftest: %d FAILURE(S)\n", failures);
  return 1;
}
