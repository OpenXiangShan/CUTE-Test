#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

#include "svdpi.h"

#include "nemu_golden_reference.h"
#include "sequence_format.h"
#include "sequence_releases.h"
#include "scoreboard.h"
#include "tilelink_memory.h"
#include "watchdog.h"

namespace {

using cute::verification::AmuCtrl;
using cute::verification::Sequence;
using cute::verification::SequenceReleases;
using cute::verification::SequenceCompletion;
using cute::verification::SequenceMatrixResponse;
using cute::verification::SequenceResponseRule;
using cute::verification::Scoreboard;
using cute::verification::TileLinkA;
using cute::verification::TileLinkD;
using cute::verification::TileLinkMemory;
using cute::verification::TileLinkResponseOverride;
using cute::verification::load_sequence_json;
using cute::verification::ProgressWatchdog;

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

void put_u64(svLogicVecVal* destination, uint64_t value) {
  const std::array<uint32_t, 2> words = {
      static_cast<uint32_t>(value), static_cast<uint32_t>(value >> 32)};
  put_vector(destination, words.size(), words.data(), words.size());
}

class Runner {
 public:
  void initialize(const char* path, const char* nemu_golden_path) {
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
      if (nemu_golden_path != nullptr && *nemu_golden_path != '\0') {
        nemu_golden_enabled_ = true;
        std::vector<cute::verification::SequenceMemoryExpect> expectations;
        std::string error;
        if (!cute::verification::generate_nemu_golden_expectations(
                test_, nemu_golden_path, &expectations, &error,
                cute::verification::GoldenMode::kTestTop)) {
          fail("NEMU golden model failed: " + error);
          return;
        }
        nemu_golden_expectations_ = expectations.size();
        for (const auto& expectation : expectations) {
          scoreboard_.expect_memory(expectation.address, expectation.bytes);
        }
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
             svLogicVecVal* d_source, svLogicVecVal* d_ame_index,
             svLogic* d_sink, svLogic* d_denied,
             svLogicVecVal* d_data, svLogic* d_corrupt) {
    const bool in_reset = phase_ == Phase::kReset || runtime_reset_remaining_ != 0;
    drove_runtime_reset_ = runtime_reset_remaining_ != 0;
    put_scalar(reset, in_reset);
    put_scalar(ctrl_reset, in_reset);
    drove_a_ready_ = !in_reset && a_ready_for_current_request();
    put_scalar(a_ready, drove_a_ready_);

    prepare_operation();
    put_scalar(amu_valid, amu_pending_ && !in_reset);
    const uint32_t op_word = amu_pending_ ? current_command_.op : 0;
    put_vector(amu_op, 1, &op_word, 1);
    const AmuCtrl mapped = SequenceReleases::map_command(current_command_);
    put_vector(amu_data, mapped.data.size(), mapped.data.data(), mapped.data.size());

    activate_ready_matrix_response();
    put_scalar(matrix_valid, !in_reset && matrix_active_);
    if (!in_reset && matrix_active_) {
      const uint64_t source = matrix_response_.source;
      const uint32_t channel = matrix_response_.channel;
      put_u64(matrix_source, source);
      put_vector(matrix_data, 16, matrix_response_.data.data(), matrix_response_.data.size());
      put_vector(matrix_channel, 1, &channel, 1);
    } else {
      put_vector(matrix_source, 2, nullptr, 0);
      put_vector(matrix_data, 16, nullptr, 0);
      put_vector(matrix_channel, 1, nullptr, 0);
    }

    driven_d_response_ = in_reset ? TileLinkD{} : memory_.drive_response();
    const TileLinkD& response = driven_d_response_;
    const uint32_t opcode = response.opcode;
    const uint32_t param = response.param;
    const uint32_t size = response.size;
    const uint32_t source = response.source;
    const uint64_t ame_index = response.ame_index;
    put_scalar(d_valid, response.valid);
    put_vector(d_opcode, 1, &opcode, 1);
    put_vector(d_param, 1, &param, 1);
    put_vector(d_size, 1, &size, 1);
    put_vector(d_source, 1, &source, 1);
    put_u64(d_ame_index, ame_index);
    put_scalar(d_sink, response.sink);
    put_scalar(d_denied, response.denied);
    put_vector(d_data, 8, response.data.data(), response.data.size());
    put_scalar(d_corrupt, response.corrupt);
  }

  void observe(svLogic amu_ready, svLogic mrelease_valid,
               const svLogicVecVal* mrelease, svLogic matrix_ready,
               svLogic task_busy, svLogic a_valid,
               const svLogicVecVal* a_opcode, const svLogicVecVal* a_param,
               const svLogicVecVal* a_size, const svLogicVecVal* a_source,
               const svLogicVecVal* a_address,
               const svLogicVecVal* a_ame_index,
               const svLogicVecVal* a_matrix, const svLogicVecVal* a_mask,
               const svLogicVecVal* a_data, svLogic a_corrupt,
               svLogic d_ready) {
    if (done_) return;
    ++cycles_;
    if (phase_ == Phase::kReset) {
      if (--reset_remaining_ == 0) {
        phase_ = Phase::kIssue;
        // First op is about to be driven; start watching from here.  The
        // reset phase itself is expected silence, not a deadlock.
        watchdog_.arm(cycles_, operation_index_ + mrelease_pulse_count_ +
                                    d_fire_count_ + matrix_fire_count_);
        watchdog_.set_phase("issue");
      }
      return;
    }
    if (drove_runtime_reset_) {
      releases_.cancel_pending();
      if (--runtime_reset_remaining_ == 0) runtime_reset_seen_ = true;
      return;
    }
    if (amu_pending_ && is_one(amu_ready)) releases_.accept(current_command_);
    if (is_one(mrelease_valid)) {
      const uint32_t physical = static_cast<uint32_t>(get_vector(mrelease, 1));
      releases_.observe(physical);
      release_mask_ |= physical;
      ++mrelease_pulse_count_;
    }

    TileLinkA request = decode_request(a_valid, a_opcode, a_param, a_size,
                                       a_source, a_address, a_mask, a_data,
                                       a_corrupt, a_ame_index, a_matrix);
    if (request.valid && !drove_a_ready_) {
      observe_stalled_a(request);
      if (done_) return;
    }
    request.valid = request.valid && drove_a_ready_;

    if (matrix_active_ && driven_d_response_.valid) {
      matrix_response_raced_ = true;
    }
    if (matrix_active_ && is_one(matrix_ready)) {
      matrix_response_seen_ = true;
      matrix_active_ = false;
      ++matrix_fire_count_;
    }
    const bool d_fired = driven_d_response_.valid && is_one(d_ready);
    if (d_fired) {
      observe_normal_response(driven_d_response_.source);
      ++d_tag_counts_[driven_d_response_.ame_index & 0x7];
      last_d_ame_index_ = driven_d_response_.ame_index;
      ++d_fire_count_;
    }

    if (request.valid) {
      ++a_tag_counts_[request.ame_index & 0x7];
      last_a_ame_index_ = request.ame_index;
      const uint64_t request_index = a_fire_count_;
      const SequenceResponseRule* response_rule = find_response_rule(request_index);
      const SequenceMatrixResponse* matrix_rule = find_matrix_rule(request_index);
      TileLinkResponseOverride response_override;
      if (response_rule != nullptr) {
        response_override.has_delay = true;
        response_override.delay = response_rule->delay;
      }
      if (matrix_rule != nullptr) {
        if (request.opcode != 4) {
          fail("matrix response rule selected a non-Get request");
          return;
        }
        response_override.suppress = true;
        schedule_matrix_response(*matrix_rule, request);
      } else if (request.opcode == 4 && response_rule == nullptr) {
        response_override.suppress = true;
        schedule_memory_matrix_response(request);
      }
      if (response_override.suppress || response_override.has_delay) {
        memory_.set_next_response_override(response_override);
      }
      const size_t pending_before = memory_.pending_response_count();
      memory_.observe(request, is_one(d_ready));
      if (!memory_.last_error().empty()) {
        fail(memory_.last_error());
        return;
      }
      // A Get queues data beats; a multibeat Put queues just one Ack, on its
      // last beat. Track the actual queue additions when detecting reordering.
      const size_t pending_after = memory_.pending_response_count() + d_fired;
      for (size_t index = pending_before; index < pending_after; ++index) {
        normal_response_sources_.push_back(request.source);
      }
      ++a_fire_count_;
      arm_reset_event_if_needed();
    } else {
      memory_.observe(request, is_one(d_ready));
      if (!memory_.last_error().empty()) {
        fail(memory_.last_error());
        return;
      }
    }

    // Single feed point for the progress watchdog, after this cycle's
    // TileLink handshakes and before the phase branches (each of which
    // returns early).  The kReset / runtime-reset early exits above keep
    // reset silence out of the quiet window by construction.  Stamp = amu
    // accepts + mrelease pulses + D-channel deliveries + matrix-data beats
    // (A-fires are request-side churn; see watchdog.h).
    watchdog_.tick(cycles_, operation_index_ + mrelease_pulse_count_ +
                                d_fire_count_ + matrix_fire_count_);
    if (watchdog_.tripped()) {
      fail(watchdog_message(task_busy));
      return;
    }

    if (phase_ == Phase::kIssue) {
      if (amu_pending_) {
        if (is_one(amu_ready)) {
          amu_pending_ = false;
          ++operation_index_;
          watchdog_.note_backlog(operation_index_);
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
          (releases_.logical_mask() & completion.release_mask) == completion.release_mask;
      const bool idle = !completion.task_idle ||
                        (task_busy_seen_ && !is_one(task_busy));
      if (release_seen && idle) {
        // Completion satisfied: drain is expected silence, stop watching.
        watchdog_.disarm();
        begin_drain();
      } else if (++completion_wait_ >= completion.timeout) {
        std::ostringstream message;
        message << "completion condition was not reached: expected release mask 0x"
                << std::hex << completion.release_mask << ", observed 0x"
                << releases_.logical_mask() << ", physical 0x" << release_mask_
                << std::dec << ", task busy seen "
                << std::boolalpha << task_busy_seen_ << ", task busy now "
                << is_one(task_busy) << ", accepted operations "
                << operation_index_ << '/' << test_.operations.size()
                << ", TileLink A handshakes " << a_fire_count_
                << ", TileLink D handshakes " << d_fire_count_
                << ", pending responses " << memory_.pending_response_count()
                << ", matrix responses scheduled " << matrix_schedule_count_
                << ", matrix handshakes " << matrix_fire_count_
                << ", matrix queued " << matrix_scheduled_.size();
        message << ", A tags [";
        for (size_t tag = 0; tag < a_tag_counts_.size(); ++tag) {
          if (tag != 0) message << ',';
          message << tag << ':' << a_tag_counts_[tag];
        }
        message << "], D tags [";
        for (size_t tag = 0; tag < d_tag_counts_.size(); ++tag) {
          if (tag != 0) message << ',';
          message << tag << ':' << d_tag_counts_[tag];
        }
        message << "], last A AmeIndex 0x" << std::hex << last_a_ame_index_
                << ", last D AmeIndex 0x" << last_d_ame_index_ << std::dec;
        if (matrix_active_) {
          message << ", blocked matrix source 0x" << std::hex
                  << matrix_response_.source << std::dec
                  << ", channel "
                  << static_cast<unsigned>(matrix_response_.channel);
        }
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

  struct MatrixResponse {
    uint64_t ready_cycle = 0;
    uint64_t source = 0;
    uint8_t external_source = 0;
    uint8_t channel = 0;
    std::array<uint32_t, 16> data{};
  };

  TileLinkA decode_request(svLogic a_valid, const svLogicVecVal* a_opcode,
                           const svLogicVecVal* a_param,
                           const svLogicVecVal* a_size,
                           const svLogicVecVal* a_source,
                           const svLogicVecVal* a_address,
                           const svLogicVecVal* a_mask,
                           const svLogicVecVal* a_data, svLogic a_corrupt,
                           const svLogicVecVal* a_ame_index,
                           const svLogicVecVal* a_matrix) const {
    TileLinkA request;
    request.valid = is_one(a_valid);
    if (!request.valid) return request;
    request.opcode = static_cast<uint8_t>(get_vector(a_opcode, 1));
    request.param = static_cast<uint8_t>(get_vector(a_param, 1));
    request.size = static_cast<uint8_t>(get_vector(a_size, 1));
    request.source = static_cast<uint8_t>(get_vector(a_source, 1));
    request.ame_index = get_vector(a_ame_index, 2);
    request.matrix = static_cast<uint8_t>(get_vector(a_matrix, 1));
    request.address = get_vector(a_address, 2);
    request.mask = static_cast<uint32_t>(get_vector(a_mask, 1));
    request.corrupt = is_one(a_corrupt);
    for (size_t index = 0; index < request.data.size(); ++index) {
      request.data[index] = static_cast<uint32_t>(get_vector(a_data + index, 1));
    }
    return request;
  }

  bool a_ready_for_current_request() const {
    for (const auto& stall : test_.transport.a_stalls) {
      if (stall.before_request == a_fire_count_ &&
          stalled_request_completed_ != stall.before_request) {
        return false;
      }
    }
    return true;
  }

  void observe_stalled_a(const TileLinkA& /*request*/) {
    a_stalled_ = true;
    ++stalled_a_cycles_;
    for (const auto& stall : test_.transport.a_stalls) {
      if (stall.before_request == a_fire_count_ &&
          stalled_a_cycles_ >= stall.cycles) {
        stalled_request_completed_ = stall.before_request;
        stalled_a_cycles_ = 0;
        return;
      }
    }
  }

  const SequenceResponseRule* find_response_rule(uint64_t request_index) const {
    for (const auto& rule : test_.transport.responses) {
      if (rule.request_index == request_index) return &rule;
    }
    return nullptr;
  }

  const SequenceMatrixResponse* find_matrix_rule(uint64_t request_index) const {
    for (const auto& rule : test_.transport.matrix_responses) {
      if (rule.request_index == request_index) return &rule;
    }
    return nullptr;
  }

  void schedule_matrix_response(const SequenceMatrixResponse& rule,
                                const TileLinkA& request) {
    MatrixResponse response;
    response.ready_cycle = cycles_ + rule.delay;
    response.external_source = request.source;
    response.source = request.ame_index;
    // TLXbar numbers its input prefixes in reverse order (input 0 -> 7).
    response.channel = 7 - (request.source >> 2);
    for (size_t word = 0; word < response.data.size(); ++word) {
      response.data[word] = static_cast<uint32_t>(rule.bytes[word * 4]) |
          static_cast<uint32_t>(rule.bytes[word * 4 + 1]) << 8 |
          static_cast<uint32_t>(rule.bytes[word * 4 + 2]) << 16 |
          static_cast<uint32_t>(rule.bytes[word * 4 + 3]) << 24;
    }
    matrix_scheduled_.push_back(response);
    ++matrix_schedule_count_;
  }

  void schedule_memory_matrix_response(const TileLinkA& request) {
    MatrixResponse response;
    response.ready_cycle = cycles_ + test_.memory_response_latency +
                           request.source * test_.memory_response_source_delay;
    response.external_source = request.source;
    response.source = request.ame_index;
    response.channel = 7 - (request.source >> 2);
    const std::vector<uint8_t> bytes = memory_.read(request.address, 64);
    for (size_t word = 0; word < response.data.size(); ++word) {
      response.data[word] = static_cast<uint32_t>(bytes[word * 4]) |
          static_cast<uint32_t>(bytes[word * 4 + 1]) << 8 |
          static_cast<uint32_t>(bytes[word * 4 + 2]) << 16 |
          static_cast<uint32_t>(bytes[word * 4 + 3]) << 24;
    }
    matrix_scheduled_.push_back(response);
    ++matrix_schedule_count_;
  }

  void activate_ready_matrix_response() {
    if (matrix_active_ || matrix_scheduled_.empty()) return;
    for (auto it = matrix_scheduled_.begin(); it != matrix_scheduled_.end(); ++it) {
      if (it->ready_cycle <= cycles_) {
        matrix_response_ = *it;
        matrix_scheduled_.erase(it);
        matrix_active_ = true;
        return;
      }
    }
  }

  void observe_normal_response(uint8_t source) {
    const auto found = std::find(normal_response_sources_.begin(),
                                 normal_response_sources_.end(), source);
    if (found == normal_response_sources_.end()) return;
    if (found != normal_response_sources_.begin()) cross_source_reordered_ = true;
    normal_response_sources_.erase(found);
  }

  void arm_reset_event_if_needed() {
    for (const auto& event : test_.reset_events) {
      if (event.after_a_fire != a_fire_count_ ||
          reset_event_completed_ == event.after_a_fire) {
        continue;
      }
      reset_with_outstanding_seen_ = !normal_response_sources_.empty() ||
          matrix_active_ || !matrix_scheduled_.empty() ||
          memory_.pending_response_count() != 0;
      runtime_reset_remaining_ = event.cycles;
      reset_event_completed_ = event.after_a_fire;
      if (event.cancel_outstanding_responses) {
        memory_.clear_responses();
        normal_response_sources_.clear();
        matrix_scheduled_.clear();
        matrix_active_ = false;
      }
      return;
    }
  }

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
    releases_ = SequenceReleases{};
    mrelease_pulse_count_ = 0;
    task_busy_seen_ = false;
    runtime_reset_remaining_ = 0;
    drove_runtime_reset_ = false;
    drove_a_ready_ = true;
    a_fire_count_ = 0;
    d_fire_count_ = 0;
    matrix_schedule_count_ = 0;
    matrix_fire_count_ = 0;
    a_tag_counts_.fill(0);
    d_tag_counts_.fill(0);
    last_a_ame_index_ = 0;
    last_d_ame_index_ = 0;
    stalled_request_completed_ = static_cast<uint64_t>(-1);
    stalled_a_cycles_ = 0;
    normal_response_sources_.clear();
    matrix_scheduled_.clear();
    matrix_active_ = false;
    reset_event_completed_ = static_cast<uint64_t>(-1);
    a_stalled_ = false;
    cross_source_reordered_ = false;
    matrix_response_seen_ = false;
    matrix_response_raced_ = false;
    runtime_reset_seen_ = false;
    reset_with_outstanding_seen_ = false;
    nemu_golden_enabled_ = false;
    nemu_golden_expectations_ = 0;
    watchdog_ = ProgressWatchdog();
    watchdog_.configure(ProgressWatchdog::default_limit_from_env());
    done_ = false;
    passed_ = true;
    message_.clear();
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

  // Trip message for the progress watchdog; mirrors the Verilator
  // SequenceExecutor wording (see sequence.cpp) so tooling greps one
  // pattern, plus the TileLink handshake totals this runner tracks.
  std::string watchdog_message(svLogic task_busy) {
    std::ostringstream message;
    message << ProgressWatchdog::signature() << " "
            << watchdog_.limit() << " cycles (last progress at cycle "
            << watchdog_.last_progress_cycle() << ", phase "
            << watchdog_.phase() << "), ops accepted " << operation_index_
            << '/' << test_.operations.size()
            << ", task_busy " << std::boolalpha << is_one(task_busy)
            << std::noboolalpha << ", release_mask 0x" << std::hex
            << release_mask_ << std::dec
            << ", TileLink A handshakes " << a_fire_count_
            << ", TileLink D handshakes " << d_fire_count_
            << ", matrix handshakes " << matrix_fire_count_
            << ", pending responses " << memory_.pending_response_count();
    return message.str();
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
        (releases_.logical_mask() & *test_.expect_release_mask) != *test_.expect_release_mask) {
      std::ostringstream message;
      message << "release mask mismatch: expected 0x" << std::hex
              << *test_.expect_release_mask << ", observed 0x" << releases_.logical_mask()
              << ", physical 0x" << release_mask_;
      fail(message.str());
      return;
    }
    const auto report = scoreboard_.check(memory_);
    if (!report.passed) {
      fail("result check failed:\n" + report.message);
      return;
    }
    for (const auto& goal : test_.coverage_goals) {
      const bool hit =
          (goal == "a_stalled" && a_stalled_) ||
          (goal == "cross_source_reordered" && cross_source_reordered_) ||
          (goal == "matrix_response_seen" && matrix_response_seen_) ||
          (goal == "matrix_response_raced" && matrix_response_raced_) ||
          (goal == "runtime_reset_seen" && runtime_reset_seen_) ||
          (goal == "reset_with_outstanding_seen" && reset_with_outstanding_seen_);
      if (!hit) {
        fail("coverage goal was not observed: " + goal);
        return;
      }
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
    if (nemu_golden_enabled_) {
      message << "; NEMU compared " << nemu_golden_expectations_
              << " store row(s)";
    }
    if (!test_.coverage_goals.empty()) {
      message << " (coverage goals:";
      for (const auto& goal : test_.coverage_goals) message << ' ' << goal;
      message << ')';
    }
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
  SequenceReleases releases_;
  uint64_t mrelease_pulse_count_ = 0;
  bool task_busy_seen_ = false;
  uint64_t runtime_reset_remaining_ = 0;
  bool drove_runtime_reset_ = false;
  bool drove_a_ready_ = true;
  uint64_t a_fire_count_ = 0;
  uint64_t d_fire_count_ = 0;
  uint64_t matrix_schedule_count_ = 0;
  uint64_t matrix_fire_count_ = 0;
  std::array<uint64_t, 8> a_tag_counts_{};
  std::array<uint64_t, 8> d_tag_counts_{};
  uint64_t last_a_ame_index_ = 0;
  uint64_t last_d_ame_index_ = 0;
  uint64_t stalled_request_completed_ = static_cast<uint64_t>(-1);
  uint64_t stalled_a_cycles_ = 0;
  std::vector<uint8_t> normal_response_sources_;
  std::vector<MatrixResponse> matrix_scheduled_;
  MatrixResponse matrix_response_{};
  bool matrix_active_ = false;
  TileLinkD driven_d_response_{};
  uint64_t reset_event_completed_ = static_cast<uint64_t>(-1);
  bool a_stalled_ = false;
  bool cross_source_reordered_ = false;
  bool matrix_response_seen_ = false;
  bool matrix_response_raced_ = false;
  bool runtime_reset_seen_ = false;
  bool reset_with_outstanding_seen_ = false;
  bool nemu_golden_enabled_ = false;
  size_t nemu_golden_expectations_ = 0;
  ProgressWatchdog watchdog_;
  bool done_ = false;
  bool passed_ = false;
  std::string message_;
};

Runner runner;

}  // namespace

extern "C" void cute_vcs_init(const char* case_path,
                              const char* nemu_golden_path) {
  runner.initialize(case_path, nemu_golden_path);
}

extern "C" void cute_vcs_drive(
    svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
    svLogicVecVal* amu_op, svLogicVecVal* amu_data, svLogic* matrix_valid,
    svLogicVecVal* matrix_source, svLogicVecVal* matrix_data,
    svLogicVecVal* matrix_channel, svLogic* a_ready, svLogic* d_valid,
    svLogicVecVal* d_opcode, svLogicVecVal* d_param, svLogicVecVal* d_size,
    svLogicVecVal* d_source, svLogicVecVal* d_ame_index,
    svLogic* d_sink, svLogic* d_denied,
    svLogicVecVal* d_data, svLogic* d_corrupt) {
  runner.drive(reset, ctrl_reset, amu_valid, amu_op, amu_data, matrix_valid,
               matrix_source, matrix_data, matrix_channel, a_ready, d_valid,
               d_opcode, d_param, d_size, d_source, d_ame_index, d_sink,
               d_denied, d_data, d_corrupt);
}

extern "C" void cute_vcs_observe(
    svLogic amu_ready, svLogic mrelease_valid, const svLogicVecVal* mrelease,
    svLogic matrix_ready, svLogic task_busy, svLogic a_valid,
    const svLogicVecVal* a_opcode, const svLogicVecVal* a_param,
    const svLogicVecVal* a_size, const svLogicVecVal* a_source,
    const svLogicVecVal* a_address, const svLogicVecVal* a_ame_index,
    const svLogicVecVal* a_matrix, const svLogicVecVal* a_mask,
    const svLogicVecVal* a_data, svLogic a_corrupt, svLogic d_ready) {
  runner.observe(amu_ready, mrelease_valid, mrelease, matrix_ready, task_busy,
                 a_valid, a_opcode, a_param, a_size, a_source, a_address,
                 a_ame_index, a_matrix, a_mask, a_data, a_corrupt, d_ready);
}

extern "C" unsigned char cute_vcs_done() { return runner.done() ? 1 : 0; }
extern "C" unsigned char cute_vcs_passed() { return runner.passed() ? 1 : 0; }
extern "C" const char* cute_vcs_message() { return runner.message().c_str(); }
