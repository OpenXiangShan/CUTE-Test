// DPI runner for the CUTE+CoupledL2+CHI DUT (TestTopWithL2) under VCS.
//
// Mirrors cute_vcs_dpi.cpp (the TestTop/TileLink runner) with the memory
// backend swapped: ChiSnCore, the same pure-logic CHI SN functional model the
// Verilator harness binds via ChiSnModel. The per-cycle semantics follow
// ChiSnModel exactly -- SN ready always high, CompData flits carry dataID*2
// on the wire, data is packed as 8 little-endian 32-bit words and dataCheck
// is odd parity per byte -- so both engines drive the DUT identically.
//
// Sequence features that only exist on the TileLink DUT surface (transport
// response rules, matrix side-door responses, A-channel stalls, reset
// events, NEMU golden, TL coverage goals) are rejected up front; none of the
// shared JSON cases use them.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

#include "svdpi.h"

#include "cute_verification/chi_sn_core.h"
#include "cute_verification/memory_reader.h"
#include "cute_verification/sequence_format.h"
#include "cute_verification/scoreboard.h"
#include "cute_verification/watchdog.h"

namespace {

using cute::verification::ChiDat;
using cute::verification::ChiReq;
using cute::verification::ChiRsp;
using cute::verification::ChiSnCore;
using cute::verification::Sequence;
using cute::verification::SequenceCompletion;
using cute::verification::Scoreboard;
using cute::verification::load_sequence_json;

constexpr uint64_t kResetCycles = 5;
constexpr uint64_t kDefaultResponseLatency = 8;

bool is_one(svLogic value) { return value == sv_1; }

using cute::verification::ProgressWatchdog;

uint64_t get_vector(const svLogicVecVal* value, size_t words) {
  uint64_t result = 0;
  for (size_t index = 0; index < words && index < 2; ++index) {
    result |= static_cast<uint64_t>(value[index].aval) << (index * 32);
  }
  return result;
}

void put_vector(svLogicVecVal* destination, size_t words,
                const uint32_t* source, size_t source_words) {
  for (size_t index = 0; index < words; ++index) {
    destination[index].aval = index < source_words ? source[index] : 0;
    destination[index].bval = 0;
  }
}

void put_scalar(svLogic* destination, bool value) {
  *destination = value ? sv_1 : sv_0;
}

// Scoreboard::check() wants a MemoryReader; ChiSnCore already has the right
// read() signature, it just does not inherit the interface.
class ChiSnMemoryReader : public cute::verification::MemoryReader {
 public:
  explicit ChiSnMemoryReader(const ChiSnCore& core) : core_(core) {}

  std::vector<uint8_t> read(uint64_t address, size_t size) const override {
    return core_.read(address, size);
  }

 private:
  const ChiSnCore& core_;
};

class Runner {
 public:
  void initialize(const char* path) {
    reset_state();
    try {
      test_ = load_sequence_json(path);
      if (!test_.transport.a_stalls.empty() ||
          !test_.transport.responses.empty() ||
          !test_.transport.matrix_responses.empty() ||
          !test_.reset_events.empty() || !test_.coverage_goals.empty()) {
        fail("transport rules / reset events / coverage goals are not "
             "supported on the L2 (CHI) DUT surface");
        return;
      }
      core_.set_response_latency(test_.memory_response_latency != 0
                                     ? test_.memory_response_latency
                                     : kDefaultResponseLatency);
      for (const auto& entry : test_.memory_init) {
        core_.load(entry.address, entry.bytes);
      }
      for (const auto& expectation : test_.memory_expect) {
        scoreboard_.expect_memory(expectation.address, expectation.bytes);
      }
    } catch (const std::exception& error) {
      fail(std::string("failed to initialize VCS L2 case: ") + error.what());
    }
  }

  void drive(svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
             svLogicVecVal* amu_op, svLogicVecVal* amu_data,
             svLogic* tx_req_ready, svLogic* tx_rsp_ready,
             svLogic* tx_dat_ready, svLogic* rx_rsp_valid,
             svLogicVecVal* rx_rsp_opcode, svLogicVecVal* rx_rsp_txn,
             svLogicVecVal* rx_rsp_dbid, svLogic* rx_dat_valid,
             svLogicVecVal* rx_dat_opcode, svLogicVecVal* rx_dat_txn,
             svLogicVecVal* rx_dat_dataid, svLogicVecVal* rx_dat_datasrc,
             svLogicVecVal* rx_dat_data, svLogicVecVal* rx_dat_check) {
    const bool in_reset = phase_ == Phase::kReset;
    put_scalar(reset, in_reset);
    put_scalar(ctrl_reset, in_reset);

    prepare_operation();
    put_scalar(amu_valid, amu_pending_ && !in_reset);
    const uint32_t op_word = amu_pending_ ? current_command_.op : 0;
    put_vector(amu_op, 1, &op_word, 1);
    put_vector(amu_data, 5, current_command_.data.data(),
               current_command_.data.size());

    // The SN never backpressures the DUT (same as ChiSnModel).
    put_scalar(tx_req_ready, true);
    put_scalar(tx_rsp_ready, true);
    put_scalar(tx_dat_ready, true);

    const bool rsp_valid = core_.rsp_out_valid();
    rsp_out_driven_ = rsp_valid;
    put_scalar(rx_rsp_valid, rsp_valid);
    if (rsp_valid) {
      const ChiRsp& rsp = core_.rsp_out();
      const uint32_t opcode = rsp.opcode;
      const uint32_t txn = rsp.txn_id;
      const uint32_t dbid = rsp.db_id;
      put_vector(rx_rsp_opcode, 1, &opcode, 1);
      put_vector(rx_rsp_txn, 1, &txn, 1);
      put_vector(rx_rsp_dbid, 1, &dbid, 1);
    } else {
      put_vector(rx_rsp_opcode, 1, nullptr, 0);
      put_vector(rx_rsp_txn, 1, nullptr, 0);
      put_vector(rx_rsp_dbid, 1, nullptr, 0);
    }

    const bool dat_valid = core_.dat_out_valid();
    dat_out_driven_ = dat_valid;
    put_scalar(rx_dat_valid, dat_valid);
    if (dat_valid) {
      const ChiDat& dat = core_.dat_out();
      const uint32_t opcode = dat.opcode;
      const uint32_t txn = dat.txn_id;
      // On the wire dataID counts 32B halves (first=0, last=2).
      const uint32_t dataid = dat.data_id * 2;
      const uint32_t datasource = 0;
      put_vector(rx_dat_opcode, 1, &opcode, 1);
      put_vector(rx_dat_txn, 1, &txn, 1);
      put_vector(rx_dat_dataid, 1, &dataid, 1);
      put_vector(rx_dat_datasrc, 1, &datasource, 1);
      // 256-bit port = 8 x 32-bit words, little-endian bytes per word.
      uint32_t words[8];
      for (size_t word = 0; word < 8; ++word) {
        uint32_t packed = 0;
        for (size_t b = 0; b < 4; ++b) {
          packed |= static_cast<uint32_t>(dat.data[word * 4 + b]) << (8 * b);
        }
        words[word] = packed;
      }
      put_vector(rx_dat_data, 8, words, 8);
      // L2Param dataCheck = "oddparity": bit i complements byte i so the
      // data+check byte pair always has odd weight.
      uint32_t data_check = 0;
      for (size_t i = 0; i < cute::verification::kChiDataBytes; ++i) {
        if ((__builtin_popcount(dat.data[i]) & 1) == 0) {
          data_check |= 1u << i;
        }
      }
      put_vector(rx_dat_check, 1, &data_check, 1);
    } else {
      put_vector(rx_dat_opcode, 1, nullptr, 0);
      put_vector(rx_dat_txn, 1, nullptr, 0);
      put_vector(rx_dat_dataid, 1, nullptr, 0);
      put_vector(rx_dat_datasrc, 1, nullptr, 0);
      put_vector(rx_dat_data, 8, nullptr, 0);
      put_vector(rx_dat_check, 1, nullptr, 0);
    }
  }

  void observe(svLogic amu_ready, svLogic mrelease_valid,
               const svLogicVecVal* mrelease, svLogic task_busy,
               svLogic tx_req_valid, const svLogicVecVal* tx_req_opcode,
               const svLogicVecVal* tx_req_txn,
               const svLogicVecVal* tx_req_size,
               const svLogicVecVal* tx_req_addr, svLogic tx_rsp_valid,
               const svLogicVecVal* tx_rsp_opcode,
               const svLogicVecVal* tx_rsp_txn, svLogic tx_dat_valid,
               const svLogicVecVal* tx_dat_opcode,
               const svLogicVecVal* tx_dat_txn,
               const svLogicVecVal* tx_dat_dataid,
               const svLogicVecVal* tx_dat_be,
               const svLogicVecVal* tx_dat_check,
               const svLogicVecVal* tx_dat_data, svLogic rx_rsp_ready,
               svLogic rx_dat_ready) {
    if (done_) return;
    ++cycles_;
    if (is_one(mrelease_valid)) {
      release_mask_ |= static_cast<uint32_t>(get_vector(mrelease, 1));
      ++mrelease_pulse_count_;
    }

    if (phase_ == Phase::kReset) {
      if (--reset_remaining_ == 0) {
        phase_ = Phase::kIssue;
        // First op is about to be driven; start watching from here.  The
        // reset phase itself is expected silence, not a deadlock.
        watchdog_.arm(cycles_, operation_index_ + mrelease_pulse_count_ +
                                    core_.milestone_stamp());
        watchdog_.set_phase("issue");
      }
      return;
    }

    // --- CHI handshake observation (SN side ready is constantly 1) ---
    if (is_one(tx_req_valid)) {
      ChiReq req;
      req.opcode = static_cast<uint32_t>(get_vector(tx_req_opcode, 1));
      req.txn_id = static_cast<uint32_t>(get_vector(tx_req_txn, 1));
      req.size = static_cast<uint8_t>(get_vector(tx_req_size, 1));
      req.addr = get_vector(tx_req_addr, 2);
      core_.on_req_fire(req);
    }
    if (is_one(tx_dat_valid)) {
      ChiDat dat;
      dat.opcode = static_cast<uint32_t>(get_vector(tx_dat_opcode, 1));
      dat.txn_id = static_cast<uint32_t>(get_vector(tx_dat_txn, 1));
      dat.data_id = static_cast<uint32_t>(get_vector(tx_dat_dataid, 1)) / 2;
      dat.be = static_cast<uint32_t>(get_vector(tx_dat_be, 1));
      dat.data_check = static_cast<uint32_t>(get_vector(tx_dat_check, 1));
      for (size_t word = 0; word < 8; ++word) {
        const uint32_t packed = static_cast<uint32_t>(
            get_vector(tx_dat_data + word, 1));
        for (size_t b = 0; b < 4; ++b) {
          dat.data[word * 4 + b] = static_cast<uint8_t>(packed >> (8 * b));
        }
      }
      core_.on_dat_fire(dat);
    }
    if (is_one(tx_rsp_valid)) {
      ChiRsp rsp;
      rsp.opcode = static_cast<uint32_t>(get_vector(tx_rsp_opcode, 1));
      rsp.txn_id = static_cast<uint32_t>(get_vector(tx_rsp_txn, 1));
      core_.on_rsp_fire(rsp);
    }
    if (rsp_out_driven_ && is_one(rx_rsp_ready)) core_.rsp_out_consume();
    if (dat_out_driven_ && is_one(rx_dat_ready)) core_.dat_out_consume();
    core_.tick();
    if (!core_.error().empty()) {
      fail("CHI SN protocol checker: " + core_.error());
      return;
    }
    // Single feed point for the progress watchdog: before the phase branches
    // (each of which returns early), after the model has absorbed this
    // cycle's handshakes.  Stamp = amu accepts + mrelease pulses + SN-side
    // completions (see watchdog.h for the churn-exclusion rationale).
    watchdog_.tick(cycles_, operation_index_ + mrelease_pulse_count_ +
                                core_.milestone_stamp());
    if (watchdog_.tripped()) {
      fail(watchdog_message(is_one(task_busy)));
      return;
    }

    if (phase_ == Phase::kIssue) {
      if (amu_pending_) {
        if (is_one(amu_ready)) {
          amu_pending_ = false;
          ++operation_index_;
          watchdog_.note_backlog(operation_index_);
          command_wait_ = 0;
          if (operation_index_ == test_.operations.size()) {
            begin_after_issue(task_busy);
          }
        } else if (++command_wait_ >= test_.command_timeout) {
          fail("operation " + std::to_string(operation_index_) +
               " was not accepted within " +
               std::to_string(test_.command_timeout) + " cycles");
        }
      }
      return;
    }
    if (phase_ == Phase::kCompletion) {
      const SequenceCompletion& completion = *test_.completion;
      task_busy_seen_ = task_busy_seen_ || is_one(task_busy);
      const bool release_seen =
          (release_mask_ & completion.release_mask) == completion.release_mask;
      const bool idle = !completion.task_idle ||
                        (task_busy_seen_ && !is_one(task_busy));
      if (release_seen && idle) {
        // Completion satisfied: drain is expected silence, stop watching.
        watchdog_.disarm();
        begin_drain();
      } else if (++completion_wait_ >= completion.timeout) {
        std::ostringstream message;
        message << "completion condition for release mask 0x" << std::hex
                << completion.release_mask << " was not satisfied within "
                << std::dec << completion.timeout << " cycles (observed 0x"
                << std::hex << release_mask_ << std::dec
                << ", task busy seen " << std::boolalpha << task_busy_seen_
                << ", task busy now " << is_one(task_busy) << ") ["
                << core_.outstanding_summary() << ']';
        fail(message.str());
      }
      return;
    }
    if (phase_ == Phase::kDrain && drain_remaining_ > 0) {
      --drain_remaining_;
      if (drain_remaining_ == 0) finish();
    }
  }

  bool done() const { return done_; }
  bool passed() const { return passed_; }
  const std::string& message() const { return message_; }

  void observe_write(svLogic fire, svLogic is_write,
                     const svLogicVecVal* beat_address,
                     const svLogicVecVal* mask,
                     const svLogicVecVal* data) {
    if (!is_one(fire) || !is_one(is_write) || done_) return;
    const uint64_t address = get_vector(beat_address, 2);
    const uint32_t mask_bits = static_cast<uint32_t>(get_vector(mask, 1));
    std::array<uint8_t, 32> bytes{};
    std::array<uint8_t, 32> byte_mask{};
    for (size_t word = 0; word < 8; ++word) {
      const uint32_t packed = static_cast<uint32_t>(get_vector(data + word, 1));
      for (size_t byte = 0; byte < 4; ++byte) {
        const size_t index = word * 4 + byte;
        bytes[index] = static_cast<uint8_t>(packed >> (byte * 8));
        byte_mask[index] = static_cast<uint8_t>((mask_bits >> index) & 1u);
      }
    }
    scoreboard_.observe_memory_write(address, bytes.data(), byte_mask.data(),
                                     bytes.size());
  }

 private:
  enum class Phase { kReset, kIssue, kCompletion, kDrain, kDone };

  void reset_state() {
    test_ = Sequence{};
    core_ = ChiSnCore(kDefaultResponseLatency);
    scoreboard_.clear();
    amu_pending_ = false;
    phase_ = Phase::kReset;
    reset_remaining_ = kResetCycles;
    operation_index_ = 0;
    command_wait_ = 0;
    completion_wait_ = 0;
    drain_remaining_ = 0;
    cycles_ = 0;
    release_mask_ = 0;
    mrelease_pulse_count_ = 0;
    task_busy_seen_ = false;
    rsp_out_driven_ = false;
    dat_out_driven_ = false;
    watchdog_ = ProgressWatchdog();
    watchdog_.configure(ProgressWatchdog::default_limit_from_env());
    done_ = false;
    passed_ = true;
    message_.clear();
  }

  // Trip message for the progress watchdog; mirrors the Verilator
  // SequenceExecutor wording (see sequence.cpp) so tooling greps one pattern.
  std::string watchdog_message(bool task_busy) {
    std::ostringstream message;
    message << ProgressWatchdog::signature() << " "
            << watchdog_.limit() << " cycles (last progress at cycle "
            << watchdog_.last_progress_cycle() << ", phase "
            << watchdog_.phase() << "), ops accepted " << operation_index_
            << ", task_busy " << std::boolalpha << task_busy << std::noboolalpha
            << ", release_mask 0x" << std::hex << release_mask_
            << " [" << core_.outstanding_summary() << ']';
    return message.str();
  }

  void prepare_operation() {
    if (phase_ != Phase::kIssue || amu_pending_ ||
        operation_index_ >= test_.operations.size()) {
      return;
    }
    current_command_ = test_.operations[operation_index_].encode();
    amu_pending_ = true;
    command_wait_ = 0;
  }

  void begin_after_issue(svLogic task_busy) {
    if (test_.completion) {
      phase_ = Phase::kCompletion;
      watchdog_.set_phase("completion");
      task_busy_seen_ = !test_.completion->task_idle || is_one(task_busy);
      completion_wait_ = 0;
    } else {
      begin_drain();
    }
  }

  void begin_drain() {
    phase_ = Phase::kDrain;
    // Reached without a completion block: drain is part of the observation
    // window, so stay armed (with a corrected phase label).
    if (watchdog_.armed()) watchdog_.set_phase("drain");
    drain_remaining_ = test_.drain_cycles;
    if (drain_remaining_ == 0) finish();
  }

  void finish() {
    if (test_.expect_release_mask &&
        (release_mask_ & *test_.expect_release_mask) !=
            *test_.expect_release_mask) {
      std::ostringstream message;
      message << "release mask mismatch: expected 0x" << std::hex
              << *test_.expect_release_mask << ", observed 0x" << release_mask_;
      fail(message.str());
      return;
    }
    const ChiSnMemoryReader reader(core_);
    const auto report = scoreboard_.check(reader);
    if (!report.passed) {
      fail("result check failed:\n" + report.message);
      return;
    }
    done_ = true;
    passed_ = true;
    phase_ = Phase::kDone;
    if (watchdog_.enabled() && !watchdog_.tripped()) {
      // Calibration hook (see watchdog.h); quiet_ holds the trailing gap
      // after disarm, max_quiet_ the largest interior gap.
      uint64_t max_gap = watchdog_.max_quiet_cycles();
      if (watchdog_.quiet_cycles() > max_gap) {
        max_gap = watchdog_.quiet_cycles();
      }
      std::fprintf(stderr, "watchdog: max quiet gap %llu cycles (limit %llu)\n",
                   static_cast<unsigned long long>(max_gap),
                   static_cast<unsigned long long>(watchdog_.limit()));
    }
    std::ostringstream message;
    message << test_.name << ": accepted " << operation_index_
            << " operations in " << cycles_ << " cycles";
    message_ = message.str();
  }

  void fail(const std::string& message) {
    done_ = true;
    passed_ = false;
    phase_ = Phase::kDone;
    message_ = test_.name.empty() ? message : test_.name + ": " + message;
  }

  Sequence test_;
  ChiSnCore core_{kDefaultResponseLatency};
  Scoreboard scoreboard_;
  cute::verification::AmuCtrl current_command_{};
  bool amu_pending_ = false;
  Phase phase_ = Phase::kReset;
  uint64_t reset_remaining_ = kResetCycles;
  size_t operation_index_ = 0;
  uint64_t command_wait_ = 0;
  uint64_t completion_wait_ = 0;
  uint64_t drain_remaining_ = 0;
  uint64_t cycles_ = 0;
  uint32_t release_mask_ = 0;
  uint64_t mrelease_pulse_count_ = 0;
  bool task_busy_seen_ = false;
  bool rsp_out_driven_ = false;
  bool dat_out_driven_ = false;
  ProgressWatchdog watchdog_;
  bool done_ = false;
  bool passed_ = false;
  std::string message_;
};

Runner runner;

}  // namespace

extern "C" void cute_vcs_l2_init(const char* case_path) {
  runner.initialize(case_path);
}

extern "C" void cute_vcs_l2_drive(
    svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
    svLogicVecVal* amu_op, svLogicVecVal* amu_data, svLogic* tx_req_ready,
    svLogic* tx_rsp_ready, svLogic* tx_dat_ready, svLogic* rx_rsp_valid,
    svLogicVecVal* rx_rsp_opcode, svLogicVecVal* rx_rsp_txn,
    svLogicVecVal* rx_rsp_dbid, svLogic* rx_dat_valid,
    svLogicVecVal* rx_dat_opcode, svLogicVecVal* rx_dat_txn,
    svLogicVecVal* rx_dat_dataid, svLogicVecVal* rx_dat_datasrc,
    svLogicVecVal* rx_dat_data, svLogicVecVal* rx_dat_check) {
  runner.drive(reset, ctrl_reset, amu_valid, amu_op, amu_data, tx_req_ready,
               tx_rsp_ready, tx_dat_ready, rx_rsp_valid, rx_rsp_opcode,
               rx_rsp_txn, rx_rsp_dbid, rx_dat_valid, rx_dat_opcode,
               rx_dat_txn, rx_dat_dataid, rx_dat_datasrc, rx_dat_data,
               rx_dat_check);
}

extern "C" void cute_vcs_l2_observe(
    svLogic amu_ready, svLogic mrelease_valid,
    const svLogicVecVal* mrelease, svLogic task_busy, svLogic tx_req_valid,
    const svLogicVecVal* tx_req_opcode, const svLogicVecVal* tx_req_txn,
    const svLogicVecVal* tx_req_size, const svLogicVecVal* tx_req_addr,
    svLogic tx_rsp_valid, const svLogicVecVal* tx_rsp_opcode,
    const svLogicVecVal* tx_rsp_txn, svLogic tx_dat_valid,
    const svLogicVecVal* tx_dat_opcode, const svLogicVecVal* tx_dat_txn,
    const svLogicVecVal* tx_dat_dataid, const svLogicVecVal* tx_dat_be,
    const svLogicVecVal* tx_dat_check, const svLogicVecVal* tx_dat_data,
    svLogic rx_rsp_ready, svLogic rx_dat_ready) {
  runner.observe(amu_ready, mrelease_valid, mrelease, task_busy, tx_req_valid,
                 tx_req_opcode, tx_req_txn, tx_req_size, tx_req_addr,
                 tx_rsp_valid, tx_rsp_opcode, tx_rsp_txn, tx_dat_valid,
                 tx_dat_opcode, tx_dat_txn, tx_dat_dataid, tx_dat_be,
                 tx_dat_check, tx_dat_data, rx_rsp_ready, rx_dat_ready);
}

extern "C" unsigned char cute_vcs_l2_done() { return runner.done() ? 1 : 0; }
extern "C" void cute_vcs_l2_observe_write(
    svLogic fire, svLogic is_write, const svLogicVecVal* beat_address,
    const svLogicVecVal* mask, const svLogicVecVal* data) {
  runner.observe_write(fire, is_write, beat_address, mask, data);
}
extern "C" unsigned char cute_vcs_l2_passed() {
  return runner.passed() ? 1 : 0;
}
extern "C" const char* cute_vcs_l2_message() {
  return runner.message().c_str();
}
