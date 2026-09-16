#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "cute_agent.h"
#include "scoreboard.h"
#include "watchdog.h"
#if CUTE_TEST_WITH_L2
#include "chi_sn_model.h"
#else
#include "memory_model.h"
#endif

#ifndef CUTE_VERIFICATION_TRACE
#define CUTE_VERIFICATION_TRACE 0
#endif
#ifndef CUTE_VERIFICATION_COVERAGE
#define CUTE_VERIFICATION_COVERAGE 0
#endif

class VerilatedContext;
class VerilatedVcdC;
class CUTE_MODEL_CLASS;

namespace cute::verification {

struct EmuConfig {
  uint64_t max_cycles = 100000;
  uint64_t seed = 1;
  uint64_t wave_begin = 0;
  uint64_t wave_end = 0;
  std::string wave_file = "cute.vcd";
  // Base path for RTL coverage output. In a coverage-enabled build, an empty
  // value defaults to "coverage.dat" and each emulator writes a unique shard.
  std::string coverage_file;
};

class CuteEmu {
 public:
  explicit CuteEmu(const EmuConfig& config = {});
  ~CuteEmu();

  CuteEmu(const CuteEmu&) = delete;
  CuteEmu& operator=(const CuteEmu&) = delete;

  void reset(unsigned cycles = 5);
  void cycle();
  void run(uint64_t cycles);
  bool run_until(const std::function<bool()>& predicate, uint64_t timeout);
  bool write_coverage(const std::string& path);
  static constexpr bool coverage_enabled() {
    return CUTE_VERIFICATION_COVERAGE != 0;
  }

  uint64_t cycle_count() const { return cycles_; }
  CUTE_MODEL_CLASS& dut();
  CuteAgent& agent() { return agent_; }
#if CUTE_TEST_WITH_L2
  ChiSnModel& memory() { return memory_; }
#else
  MemoryModel& memory() { return memory_; }
#endif
  Scoreboard& scoreboard() { return scoreboard_; }
  ScoreboardReport check_results() const { return scoreboard_.check(memory_); }
  const std::string& error() const { return error_; }

  // Progress watchdog; SequenceExecutor arms it after the first operation is
  // sent. cycle() feeds it a completion-class milestone stamp every cycle
  // (see watchdog.h), covering every path that advances the DUT.
  ProgressWatchdog& watchdog() { return watchdog_; }

 private:
  void trace(uint64_t time);

  EmuConfig config_;
  uint64_t instance_id_ = 0;
  uint64_t cycles_ = 0;
  std::unique_ptr<VerilatedContext> context_;
  std::unique_ptr<CUTE_MODEL_CLASS> dut_;
#if CUTE_VERIFICATION_TRACE
  std::unique_ptr<VerilatedVcdC> trace_file_;
#endif
  CuteAgent agent_;
#if CUTE_TEST_WITH_L2
  ChiSnModel memory_;
#else
  MemoryModel memory_;
#endif
  Scoreboard scoreboard_;
  ProgressWatchdog watchdog_;
  bool coverage_written_ = false;
  std::string error_;
};

}  // namespace cute::verification
