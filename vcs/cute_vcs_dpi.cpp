#include <cstddef>
#include <cstdint>
#include <exception>
#include <sstream>
#include <string>

#include "svdpi.h"

#include "cute_verification/sequence_format.h"
#include "cute_verification/scoreboard.h"
#include "cute_verification/tilelink_memory.h"

namespace {

using cute::verification::AmuCtrl;
using cute::verification::Sequence;
using cute::verification::SequenceCompletion;
using cute::verification::Scoreboard;
using cute::verification::TileLinkA;
using cute::verification::TileLinkD;
using cute::verification::TileLinkMemory;
using cute::verification::load_sequence_json;

constexpr uint64_t kResetCycles = 5;

bool is_one(svLogic value) { return value == sv_1; }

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

class Runner {
 public:
  void initialize(const char* path) {
    reset_state();
    try {
      test_ = load_sequence_json(path);
      memory_.set_response_latency(test_.memory_response_latency);
      memory_.set_response_source_delay(test_.memory_response_source_delay);
      for (const auto& entry : test_.memory_init) {
        memory_.load(entry.address, entry.bytes);
      }
      for (const auto& expectation : test_.memory_expect) {
        scoreboard_.expect_memory(expectation.address, expectation.bytes);
      }
    } catch (const std::exception& error) {
      fail(std::string("failed to initialize VCS case: ") + error.what());
    }
  }

  void drive(svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
             svLogicVecVal* amu_op, svLogicVecVal* amu_data,
             svLogic* matrix_valid, svLogicVecVal* matrix_source,
             svLogicVecVal* matrix_data, svLogicVecVal* matrix_channel,
             svLogic* a_ready, svLogic* d_valid, svLogicVecVal* d_opcode,
             svLogicVecVal* d_param, svLogicVecVal* d_size,
             svLogicVecVal* d_source, svLogic* d_sink, svLogic* d_denied,
             svLogicVecVal* d_data, svLogic* d_corrupt) {
    const bool in_reset = phase_ == Phase::kReset;
    put_scalar(reset, in_reset);
    put_scalar(ctrl_reset, in_reset);
    put_scalar(a_ready, true);

    prepare_operation();
    put_scalar(amu_valid, amu_pending_ && !in_reset);
    const uint32_t op_word = amu_pending_ ? current_command_.op : 0;
    put_vector(amu_op, 1, &op_word, 1);
    put_vector(amu_data, 5, current_command_.data.data(), current_command_.data.size());

    put_scalar(matrix_valid, false);
    put_vector(matrix_source, 1, nullptr, 0);
    put_vector(matrix_data, 16, nullptr, 0);
    put_vector(matrix_channel, 1, nullptr, 0);

    const TileLinkD response = memory_.drive_response();
    const uint32_t opcode = response.opcode;
    const uint32_t param = response.param;
    const uint32_t size = response.size;
    const uint32_t source = response.source;
    put_scalar(d_valid, response.valid);
    put_vector(d_opcode, 1, &opcode, 1);
    put_vector(d_param, 1, &param, 1);
    put_vector(d_size, 1, &size, 1);
    put_vector(d_source, 1, &source, 1);
    put_scalar(d_sink, response.sink);
    put_scalar(d_denied, response.denied);
    put_vector(d_data, 8, response.data.data(), response.data.size());
    put_scalar(d_corrupt, response.corrupt);
  }

  void observe(svLogic amu_ready, svLogic mrelease_valid,
               const svLogicVecVal* mrelease, svLogic /*matrix_ready*/,
               svLogic task_busy, svLogic a_valid,
               const svLogicVecVal* a_opcode, const svLogicVecVal* a_param,
               const svLogicVecVal* a_size, const svLogicVecVal* a_source,
               const svLogicVecVal* a_address, const svLogicVecVal* a_mask,
               const svLogicVecVal* a_data, svLogic a_corrupt,
               svLogic d_ready) {
    if (done_) return;
    ++cycles_;
    if (is_one(mrelease_valid)) {
      release_mask_ |= static_cast<uint32_t>(get_vector(mrelease, 1));
    }

    TileLinkA request;
    request.valid = is_one(a_valid);
    if (request.valid) {
      request.opcode = static_cast<uint8_t>(get_vector(a_opcode, 1));
      request.param = static_cast<uint8_t>(get_vector(a_param, 1));
      request.size = static_cast<uint8_t>(get_vector(a_size, 1));
      request.source = static_cast<uint8_t>(get_vector(a_source, 1));
      request.address = get_vector(a_address, 2);
      request.mask = static_cast<uint32_t>(get_vector(a_mask, 1));
      request.corrupt = is_one(a_corrupt);
      for (size_t index = 0; index < request.data.size(); ++index) {
        request.data[index] = static_cast<uint32_t>(get_vector(a_data + index, 1));
      }
    }
    memory_.observe(request, is_one(d_ready));
    if (!memory_.last_error().empty()) {
      fail(memory_.last_error());
      return;
    }

    if (phase_ == Phase::kReset) {
      if (--reset_remaining_ == 0) phase_ = Phase::kIssue;
      return;
    }
    if (phase_ == Phase::kIssue) {
      if (amu_pending_) {
        if (is_one(amu_ready)) {
          amu_pending_ = false;
          ++operation_index_;
          command_wait_ = 0;
          if (operation_index_ == test_.operations.size()) begin_after_issue(task_busy);
        } else if (++command_wait_ >= test_.command_timeout) {
          fail("operation " + std::to_string(operation_index_) +
               " was not accepted within " + std::to_string(test_.command_timeout) +
               " cycles");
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
        begin_drain();
      } else if (++completion_wait_ >= completion.timeout) {
        std::ostringstream message;
        message << "completion mask 0x" << std::hex << completion.release_mask
                << " was not reached (observed 0x" << release_mask_ << ')';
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

 private:
  enum class Phase { kReset, kIssue, kCompletion, kDrain, kDone };

  void reset_state() {
    test_ = Sequence{};
    memory_.clear();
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
    task_busy_seen_ = false;
    done_ = false;
    passed_ = true;
    message_.clear();
  }

  void prepare_operation() {
    if (phase_ != Phase::kIssue || amu_pending_ ||
        operation_index_ >= test_.operations.size()) {
      return;
    }
    current_command_ = test_.operations[operation_index_].command;
    amu_pending_ = true;
    command_wait_ = 0;
  }

  void begin_after_issue(svLogic task_busy) {
    if (test_.completion) {
      phase_ = Phase::kCompletion;
      task_busy_seen_ = !test_.completion->task_idle || is_one(task_busy);
      completion_wait_ = 0;
    } else {
      begin_drain();
    }
  }

  void begin_drain() {
    phase_ = Phase::kDrain;
    drain_remaining_ = test_.drain_cycles;
    if (drain_remaining_ == 0) finish();
  }

  void finish() {
    if (test_.expect_release_mask &&
        (release_mask_ & *test_.expect_release_mask) != *test_.expect_release_mask) {
      std::ostringstream message;
      message << "release mask mismatch: expected 0x" << std::hex
              << *test_.expect_release_mask << ", observed 0x" << release_mask_;
      fail(message.str());
      return;
    }
    const auto report = scoreboard_.check(memory_);
    if (!report.passed) {
      fail("result check failed:\n" + report.message);
      return;
    }
    done_ = true;
    passed_ = true;
    phase_ = Phase::kDone;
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
  TileLinkMemory memory_;
  Scoreboard scoreboard_;
  AmuCtrl current_command_;
  bool amu_pending_ = false;
  Phase phase_ = Phase::kReset;
  uint64_t reset_remaining_ = kResetCycles;
  size_t operation_index_ = 0;
  uint64_t command_wait_ = 0;
  uint64_t completion_wait_ = 0;
  uint64_t drain_remaining_ = 0;
  uint64_t cycles_ = 0;
  uint32_t release_mask_ = 0;
  bool task_busy_seen_ = false;
  bool done_ = false;
  bool passed_ = false;
  std::string message_;
};

Runner runner;

}  // namespace

extern "C" void cute_vcs_init(const char* case_path) { runner.initialize(case_path); }

extern "C" void cute_vcs_drive(
    svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
    svLogicVecVal* amu_op, svLogicVecVal* amu_data, svLogic* matrix_valid,
    svLogicVecVal* matrix_source, svLogicVecVal* matrix_data,
    svLogicVecVal* matrix_channel, svLogic* a_ready, svLogic* d_valid,
    svLogicVecVal* d_opcode, svLogicVecVal* d_param, svLogicVecVal* d_size,
    svLogicVecVal* d_source, svLogic* d_sink, svLogic* d_denied,
    svLogicVecVal* d_data, svLogic* d_corrupt) {
  runner.drive(reset, ctrl_reset, amu_valid, amu_op, amu_data, matrix_valid,
               matrix_source, matrix_data, matrix_channel, a_ready, d_valid,
               d_opcode, d_param, d_size, d_source, d_sink, d_denied, d_data,
               d_corrupt);
}

extern "C" void cute_vcs_observe(
    svLogic amu_ready, svLogic mrelease_valid, const svLogicVecVal* mrelease,
    svLogic matrix_ready, svLogic task_busy, svLogic a_valid,
    const svLogicVecVal* a_opcode, const svLogicVecVal* a_param,
    const svLogicVecVal* a_size, const svLogicVecVal* a_source,
    const svLogicVecVal* a_address, const svLogicVecVal* a_mask,
    const svLogicVecVal* a_data, svLogic a_corrupt, svLogic d_ready) {
  runner.observe(amu_ready, mrelease_valid, mrelease, matrix_ready, task_busy,
                 a_valid, a_opcode, a_param, a_size, a_source, a_address,
                 a_mask, a_data, a_corrupt, d_ready);
}

extern "C" unsigned char cute_vcs_done() { return runner.done() ? 1 : 0; }
extern "C" unsigned char cute_vcs_passed() { return runner.passed() ? 1 : 0; }
extern "C" const char* cute_vcs_message() { return runner.message().c_str(); }
