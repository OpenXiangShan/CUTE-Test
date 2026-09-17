#include "cute_verification/cute_emu.h"

#include <cstdlib>
#include <atomic>
#include <filesystem>
#include <stdexcept>

#include <unistd.h>

#include CUTE_MODEL_HEADER
#include "verilated.h"
#if CUTE_VERIFICATION_COVERAGE
#include "verilated_cov.h"
#endif
#if CUTE_VERIFICATION_TRACE
#include "verilated_vcd_c.h"
#endif

namespace cute::verification {
namespace {
std::atomic<uint64_t> next_instance_id{0};
}

CuteEmu::CuteEmu(const EmuConfig& config)
    : config_(config),
      instance_id_(next_instance_id.fetch_add(1)),
      context_(std::make_unique<VerilatedContext>()),
      dut_(std::make_unique<CUTE_MODEL_CLASS>(context_.get())),
      agent_(dut_.get()),
      memory_(dut_.get()) {
#if CUTE_VERIFICATION_COVERAGE
  if (config_.coverage_file.empty()) config_.coverage_file = "coverage.dat";
#endif
  const char* argv[] = {"cute-verification"};
  context_->commandArgs(1, argv);
  std::srand(static_cast<unsigned>(config_.seed));
  dut_->clock = 0;
  dut_->reset = 0;
  dut_->io_ctrl2top_reset = 0;
#if CUTE_TEST_WITH_L2
  // Static SN node id for the CHI link; the L2 stamps it into srcID fields.
  dut_->io_nodeId = 0;
  // Boundary scoreboard feed: store data resident in the write-back L2 may
  // never reach the SN memory within the run, so the scoreboard also records
  // writes observed at the io.l2Write probe (VCS twin: cute_vcs_dpi_l2.cpp).
  memory_.set_write_observer(&scoreboard_);
#endif
  agent_.reset_inputs();
  memory_.drive_inputs();
  watchdog_.configure(ProgressWatchdog::default_limit_from_env());
  dut_->eval();
#if CUTE_VERIFICATION_TRACE
  if (config_.wave_end > config_.wave_begin) {
    Verilated::traceEverOn(true);
    trace_file_ = std::make_unique<VerilatedVcdC>();
    dut_->trace(trace_file_.get(), 99);
    trace_file_->open(config_.wave_file.c_str());
  }
#else
  if (config_.wave_end > config_.wave_begin) {
    error_ = "waveform requested but CUTE_TRACE=OFF at configure time";
  }
#endif
}

CuteEmu::~CuteEmu() {
#if CUTE_VERIFICATION_TRACE
  if (trace_file_) trace_file_->close();
#endif
  if (dut_) dut_->final();
#if CUTE_VERIFICATION_COVERAGE
  if (!coverage_written_ && !config_.coverage_file.empty()) {
    write_coverage(config_.coverage_file + "." +
                   std::to_string(static_cast<unsigned long>(getpid())) + "." +
                   std::to_string(instance_id_));
  }
#endif
}

void CuteEmu::reset(unsigned cycles) {
  agent_.reset_inputs();
  for (unsigned i = 0; i < cycles; ++i) {
    dut_->reset = 1;
    dut_->io_ctrl2top_reset = 1;
    cycle();
  }
  dut_->reset = 0;
  dut_->io_ctrl2top_reset = 0;
}

void CuteEmu::cycle() {
  agent_.drive_inputs();
  memory_.drive_inputs();

  context_->time(cycles_ * 2);
  dut_->clock = 0;
  dut_->eval();
  agent_.observe_handshakes();
  memory_.observe_handshakes();
  trace(cycles_ * 2);

  context_->time(cycles_ * 2 + 1);
  dut_->clock = 1;
  dut_->eval();
  trace(cycles_ * 2 + 1);
  ++cycles_;

  watchdog_.tick(cycles_, agent_.accepted_ctrl_count()
                           + agent_.mrelease_pulse_count()
                           + memory_.milestone_stamp());

  if (memory_.last_error().size() != 0) error_ = memory_.last_error();
}

void CuteEmu::run(uint64_t cycles) {
  for (uint64_t i = 0; i < cycles; ++i) cycle();
}

bool CuteEmu::run_until(const std::function<bool()>& predicate,
                       uint64_t timeout) {
  for (uint64_t i = 0; i < timeout; ++i) {
    if (predicate()) return true;
    cycle();
    if (!error_.empty()) return false;
  }
  return predicate();
}

bool CuteEmu::write_coverage(const std::string& path) {
#if CUTE_VERIFICATION_COVERAGE
  const std::filesystem::path output(path);
  if (output.has_parent_path()) {
    std::filesystem::create_directories(output.parent_path());
  }
  context_->coveragep()->write(path.c_str());
  coverage_written_ = true;
  return true;
#else
  (void)path;
  return false;
#endif
}

CUTE_MODEL_CLASS& CuteEmu::dut() { return *dut_; }

void CuteEmu::trace(uint64_t time) {
#if CUTE_VERIFICATION_TRACE
  if (trace_file_ && time >= config_.wave_begin * 2 &&
      time <= config_.wave_end * 2) {
    trace_file_->dump(time);
  }
#else
  (void)time;
#endif
}

}  // namespace cute::verification
