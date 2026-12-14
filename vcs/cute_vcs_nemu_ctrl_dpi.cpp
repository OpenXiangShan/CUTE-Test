#include <array>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "svdpi.h"

#include "cute_verification/nemu_ctrl_memory.h"
#include "cute_verification/nemu_ctrl_model.h"
#include "cute_verification/nemu_ctrl_pack.h"
#include "cute_verification/tilelink_memory.h"

namespace {

using cute::verification::AmuCtrl;
using cute::verification::NemuCtrlEvent;
using cute::verification::NemuCtrlMemoryRow;
using cute::verification::NemuCtrlModel;
using cute::verification::TileLinkA;
using cute::verification::TileLinkD;
using cute::verification::TileLinkMemory;
using cute::verification::TileLinkResponseOverride;
using cute::verification::pack_nemu_ctrl_event;
using cute::verification::snapshot_nemu_load_memory;

const uint64_t kResetCycles = 5;
const uint64_t kLoadAddress = NemuCtrlModel::kDefaultLoadAddr;
const char* const kColor = "\033[1;36m";
const char* const kColorReset = "\033[0m";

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
  const std::array<uint32_t, 2> words = {{
      static_cast<uint32_t>(value), static_cast<uint32_t>(value >> 32)}};
  put_vector(destination, words.size(), words.data(), words.size());
}

bool read_file(const std::string& path, std::vector<uint8_t>* bytes,
               std::string* error) {
  std::ifstream input(path.c_str(), std::ios::binary);
  if (!input) {
    *error = "failed to open workload: " + path;
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size < 0) {
    *error = "failed to size workload: " + path;
    return false;
  }
  input.seekg(0, std::ios::beg);
  bytes->resize(static_cast<size_t>(size));
  if (size != 0) {
    input.read(reinterpret_cast<char*>(bytes->data()), size);
    if (!input) {
      *error = "failed to read workload: " + path;
      return false;
    }
  }
  return true;
}

uint64_t timeout_from_env(const char* name, uint64_t fallback) {
  const char* text = std::getenv(name);
  if (text == nullptr || *text == '\0') return fallback;
  char* end = nullptr;
  errno = 0;
  const unsigned long long value = std::strtoull(text, &end, 0);
  if (errno != 0 || end == text || *end != '\0' || value == 0) {
    return fallback;
  }
  return static_cast<uint64_t>(value);
}

const char* operation_name(uint8_t op) {
  switch (op) {
    case 0: return "mma";
    case 1: return "lsu";
    case 2: return "release";
    case 3: return "mzero";
    default: return "unknown";
  }
}

class Runner {
 public:
  Runner() {}

  ~Runner() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      condition_.notify_all();
    }
    if (worker_.joinable()) worker_.join();
  }

  void initialize(const char* workload_path, const char* library_path) {
    std::string error;
    if (workload_path == nullptr || *workload_path == '\0' ||
        library_path == nullptr || *library_path == '\0') {
      fail("CUTE_WORKLOAD and CUTE_NEMU_CTRL plusargs are required");
      return;
    }
    if (!read_file(workload_path, &image_, &error)) {
      fail(error);
      return;
    }
    if (image_.empty()) {
      fail("workload image is empty");
      return;
    }
    library_path_ = library_path;
    command_timeout_ = timeout_from_env("CUTE_NEMU_CTRL_COMMAND_TIMEOUT", 4096);
    release_timeout_ = timeout_from_env("CUTE_NEMU_CTRL_RELEASE_TIMEOUT", 10000);
    memory_.load(kLoadAddress, image_);
    std::cerr << kColor << "[nemu-ctrl] start VCS drive: image_bytes="
              << image_.size() << " load_addr=0x" << std::hex << kLoadAddress
              << std::dec << " command_timeout=" << command_timeout_
              << " release_timeout=" << release_timeout_ << kColorReset
              << '\n';
    worker_ = std::thread(&Runner::run_nemu, this);
  }

  void drive(svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
             svLogicVecVal* amu_op, svLogicVecVal* amu_data,
             svLogic* matrix_valid, svLogicVecVal* matrix_source,
             svLogicVecVal* matrix_data, svLogicVecVal* matrix_channel,
             svLogic* a_ready, svLogic* d_valid, svLogicVecVal* d_opcode,
             svLogicVecVal* d_param, svLogicVecVal* d_size,
             svLogicVecVal* d_source, svLogicVecVal* d_ame_index,
             svLogic* d_sink, svLogic* d_denied, svLogicVecVal* d_data,
             svLogic* d_corrupt) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!done_ && !event_active_) {
      condition_.wait(lock, [this] { return event_active_ || done_; });
    }

    const bool in_reset = cycles_ < kResetCycles;
    put_scalar(reset, in_reset);
    put_scalar(ctrl_reset, in_reset);
    put_scalar(a_ready, !in_reset);

    if (event_active_ && !event_prepared_) {
      for (size_t index = 0; index < event_rows_.size(); ++index) {
        memory_.load(event_rows_[index].address, event_rows_[index].bytes);
      }
      event_prepared_ = true;
      log_event();
    }
    const bool issue = event_active_ && event_prepared_ && !event_accepted_ &&
                       !in_reset;
    put_scalar(amu_valid, issue);
    const uint32_t op = issue ? event_command_.op : 0;
    put_vector(amu_op, 1, &op, 1);
    put_vector(amu_data, 5, issue ? event_command_.data.data() : nullptr,
               issue ? event_command_.data.size() : 0);

    activate_matrix_response();
    put_scalar(matrix_valid, !in_reset && matrix_active_);
    if (!in_reset && matrix_active_) {
      put_u64(matrix_source, matrix_response_.source);
      put_vector(matrix_data, 16, matrix_response_.data.data(),
                 matrix_response_.data.size());
      const uint32_t channel = matrix_response_.channel;
      put_vector(matrix_channel, 1, &channel, 1);
    } else {
      put_vector(matrix_source, 2, nullptr, 0);
      put_vector(matrix_data, 16, nullptr, 0);
      put_vector(matrix_channel, 1, nullptr, 0);
    }

    driven_d_response_ = in_reset ? TileLinkD() : memory_.drive_response();
    put_scalar(d_valid, driven_d_response_.valid);
    const uint32_t d_opcode_value = driven_d_response_.opcode;
    const uint32_t d_param_value = driven_d_response_.param;
    const uint32_t d_size_value = driven_d_response_.size;
    const uint32_t d_source_value = driven_d_response_.source;
    put_vector(d_opcode, 1, &d_opcode_value, 1);
    put_vector(d_param, 1, &d_param_value, 1);
    put_vector(d_size, 1, &d_size_value, 1);
    put_vector(d_source, 1, &d_source_value, 1);
    put_u64(d_ame_index, driven_d_response_.ame_index);
    put_scalar(d_sink, driven_d_response_.sink);
    put_scalar(d_denied, driven_d_response_.denied);
    put_vector(d_data, 8, driven_d_response_.data.data(),
               driven_d_response_.data.size());
    put_scalar(d_corrupt, driven_d_response_.corrupt);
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
    std::lock_guard<std::mutex> lock(mutex_);
    if (done_) return;
    ++cycles_;
    uint32_t release = 0;
    if (is_one(mrelease_valid)) {
      release = static_cast<uint32_t>(get_vector(mrelease, 1));
      release_mask_ |= release;
      ++mrelease_pulse_count_;
    }
    if (cycles_ <= kResetCycles) return;

    if (matrix_active_ && is_one(matrix_ready)) matrix_active_ = false;

    TileLinkA request = decode_request(
        a_valid, a_opcode, a_param, a_size, a_source, a_address, a_mask,
        a_data, a_corrupt, a_ame_index, a_matrix);
    if (request.valid && request.opcode <= 1) {
      for (size_t byte = 0; byte < TileLinkMemory::kBeatBytes; ++byte) {
        if (request.opcode == 1 && ((request.mask >> byte) & 1u) == 0) {
          continue;
        }
        if ((a_data[byte / 4].bval & (0xffu << ((byte % 4) * 8))) != 0) {
          std::ostringstream message;
          message << "TileLink Put has unknown data at base 0x" << std::hex
                  << request.address << std::dec << " (beat byte " << byte
                  << ")";
          fail_locked(message.str());
          return;
        }
      }
    }
    if (request.valid && request.opcode == 4) {
      TileLinkResponseOverride suppress;
      suppress.suppress = true;
      memory_.set_next_response_override(suppress);
      schedule_matrix_response(request);
    }
    memory_.observe(request, is_one(d_ready));
    if (!memory_.last_error().empty()) {
      fail_locked(memory_.last_error());
      return;
    }

    if (!event_active_) return;
    if (!event_accepted_) {
      if (is_one(amu_ready)) {
        event_accepted_ = true;
        ++accepted_operations_;
        command_wait_ = 0;
        const bool is_store = event_.op == 1 && event_.sat != 0;
        if (event_.op != 2 && !is_store) complete_event_locked();
      } else if (++command_wait_ >= command_timeout_) {
        fail_locked("AMU command was not accepted within timeout");
        return;
      }
    }
    if (event_active_ && event_accepted_ && event_.op == 1 && event_.sat != 0) {
      // Wait for the matrix store to retire before advancing NEMU so the next
      // callback compares completed DUT writeback bytes.
      ++store_wait_;
      if (store_wait_ >= 4 && !is_one(task_busy)) {
        complete_event_locked();
      } else if (store_wait_ >= release_timeout_) {
        fail_locked("matrix store did not complete within timeout");
        return;
      }
    }
    if (event_active_ && event_accepted_ && event_.op == 2) {
      const uint32_t sync_bit = 1u << (event_.mtilem & 31u);
      if (mrelease_pulse_count_ > release_pulse_start_ &&
          (release & sync_bit) != 0) {
        std::cerr << kColor << "[nemu-ctrl] cyc " << cycles_
                  << " mrelease sync=" << unsigned(event_.mtilem & 31u)
                  << " observed; advancing NEMU msync" << kColorReset << '\n';
        complete_event_locked();
      } else if (++release_wait_ >= release_timeout_) {
        std::ostringstream message;
        message << "DUT mrelease bit " << unsigned(event_.mtilem & 31u)
                << " was not observed within timeout (mask 0x" << std::hex
                << release_mask_ << ')';
        fail_locked(message.str());
      }
    }
  }

  bool done() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return done_;
  }

  bool passed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return passed_;
  }

  std::string message() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return message_;
  }

 private:
  struct MatrixResponse {
    uint64_t ready_cycle = 0;
    uint64_t source = 0;
    uint8_t channel = 0;
    std::array<uint32_t, 16> data;
    MatrixResponse() { data.fill(0); }
  };

  TileLinkA decode_request(svLogic valid, const svLogicVecVal* opcode,
                           const svLogicVecVal* param,
                           const svLogicVecVal* size,
                           const svLogicVecVal* source,
                           const svLogicVecVal* address,
                           const svLogicVecVal* mask,
                           const svLogicVecVal* data, svLogic corrupt,
                           const svLogicVecVal* ame_index,
                           const svLogicVecVal* matrix) const {
    TileLinkA request;
    request.valid = is_one(valid);
    if (!request.valid) return request;
    request.opcode = static_cast<uint8_t>(get_vector(opcode, 1));
    request.param = static_cast<uint8_t>(get_vector(param, 1));
    request.size = static_cast<uint8_t>(get_vector(size, 1));
    request.source = static_cast<uint8_t>(get_vector(source, 1));
    request.address = get_vector(address, 2);
    request.mask = static_cast<uint32_t>(get_vector(mask, 1));
    request.ame_index = get_vector(ame_index, 2);
    request.matrix = static_cast<uint8_t>(get_vector(matrix, 1));
    request.corrupt = is_one(corrupt);
    for (size_t index = 0; index < request.data.size(); ++index) {
      request.data[index] =
          static_cast<uint32_t>(get_vector(data + index, 1));
    }
    return request;
  }

  void schedule_matrix_response(const TileLinkA& request) {
    MatrixResponse response;
    response.ready_cycle = cycles_;
    response.source = request.ame_index;
    response.channel = static_cast<uint8_t>(7 - (request.source >> 2));
    const std::vector<uint8_t> bytes = memory_.read(request.address, 64);
    for (size_t word = 0; word < response.data.size(); ++word) {
      response.data[word] = static_cast<uint32_t>(bytes[word * 4]) |
          static_cast<uint32_t>(bytes[word * 4 + 1]) << 8 |
          static_cast<uint32_t>(bytes[word * 4 + 2]) << 16 |
          static_cast<uint32_t>(bytes[word * 4 + 3]) << 24;
    }
    matrix_scheduled_.push_back(response);
  }

  void activate_matrix_response() {
    if (matrix_active_ || matrix_scheduled_.empty()) return;
    for (std::deque<MatrixResponse>::iterator it = matrix_scheduled_.begin();
         it != matrix_scheduled_.end(); ++it) {
      if (it->ready_cycle <= cycles_) {
        matrix_response_ = *it;
        matrix_scheduled_.erase(it);
        matrix_active_ = true;
        return;
      }
    }
  }

  void log_event() const {
    std::ostringstream line;
    line << "[nemu-ctrl] cyc " << cycles_ << " #" << accepted_operations_
         << ' ' << operation_name(event_.op) << "(op=" << unsigned(event_.op)
         << ") pc=0x" << std::hex << event_.pc << std::dec;
    if (event_.op == 1) {
      line << " md=" << unsigned(event_.md) << " store=" << unsigned(event_.sat)
           << " transpose=" << unsigned(event_.isfp)
           << " targetA=" << unsigned(event_.types2)
           << " targetAcc=" << unsigned(event_.types1)
           << " ew=" << unsigned(event_.typed) << " rows=" << event_.mtilem
           << " cols=" << event_.mtilen << " addr=0x" << std::hex
           << event_.base << " stride=0x" << event_.stride << std::dec;
    } else if (event_.op == 2) {
      line << " sync=" << unsigned(event_.mtilem & 31u);
    }
    std::cerr << kColor << line.str() << kColorReset << '\n';
  }

  void complete_event_locked() {
    event_complete_ = true;
    condition_.notify_all();
  }

  void fail(const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    fail_locked(message);
  }

  void fail_locked(const std::string& message) {
    if (done_) return;
    message_ = "nemu-ctrl: " + message;
    passed_ = false;
    done_ = true;
    stopping_ = true;
    condition_.notify_all();
  }

  void run_nemu() {
    std::string error;
    if (!model_.open(library_path_, &error) || !model_.initialize(&error) ||
        !model_.load_image(kLoadAddress, image_, &error)) {
      fail(error);
      return;
    }
    if (!model_.register_amu_callback(
            [this](const NemuCtrlEvent& event) { handle_event(event); },
            &error)) {
      fail(error);
      return;
    }

    for (;;) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
      }
      if (!model_.exec(&error)) {
        fail(error);
        return;
      }
      if (!compare_pending_stores(&error)) {
        fail(error);
        return;
      }
      pending_stores_.clear();
      const int status = model_.status();
      if (status == NemuCtrlModel::kStatusHaltOk) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        if (accepted_operations_ == 0) {
          fail_locked("NEMU halted without emitting any AMU control events");
          return;
        }
        std::ostringstream result;
        result << "nemu-ctrl: ok; accepted " << accepted_operations_
               << " AMU ops in " << cycles_ << " cycles; release_mask 0x"
               << std::hex << release_mask_;
        message_ = result.str();
        passed_ = true;
        done_ = true;
        condition_.notify_all();
        return;
      }
      if (status != NemuCtrlModel::kStatusRunning) {
        fail("NEMU ended with status " + std::to_string(status));
        return;
      }
    }
  }

  void handle_event(const NemuCtrlEvent& event) {
    std::string error;
    AmuCtrl command;
    std::vector<NemuCtrlMemoryRow> rows;

    // ctrl_exec() may run several instructions before returning.  A matrix
    // store's NEMU memory is updated after its AMU callback returns, so the
    // next callback is the first point where that store can be compared
    // before a later store overwrites the same C matrix location.
    if (!compare_pending_stores(&error)) {
      fail(error);
      return;
    }
    pending_stores_.clear();

    if (!snapshot_nemu_load_memory(model_, event, &rows, &error) ||
        !pack_nemu_ctrl_event(event, &command, &error)) {
      fail(error);
      return;
    }
    if (event.op == 1 && event.sat != 0) {
      std::vector<NemuCtrlMemoryRow> store_rows;
      if (!describe_nemu_matrix_rows(event, &store_rows, &error)) {
        fail(error);
        return;
      }
      pending_stores_.push_back(std::move(store_rows));
    }

    std::unique_lock<std::mutex> lock(mutex_);
    condition_.wait(lock, [this] { return !event_active_ || stopping_; });
    if (stopping_) return;
    event_ = event;
    event_command_ = command;
    event_rows_.swap(rows);
    event_active_ = true;
    event_prepared_ = false;
    event_accepted_ = false;
    event_complete_ = false;
    command_wait_ = 0;
    release_wait_ = 0;
    store_wait_ = 0;
    release_pulse_start_ = mrelease_pulse_count_;
    condition_.notify_all();
    condition_.wait(lock, [this] { return event_complete_ || stopping_; });
    if (stopping_) return;
    const bool release = event_.op == 2;
    const uint8_t sync_idx = static_cast<uint8_t>(event_.mtilem & 31u);
    event_active_ = false;
    event_rows_.clear();
    condition_.notify_all();
    lock.unlock();

    if (release && !model_.msync_advance(sync_idx, &error)) fail(error);
  }

  bool compare_pending_stores(std::string* error) {
    for (const auto& rows : pending_stores_) {
      if (!compare_nemu_memory_rows(model_, rows, memory_, error)) return false;
    }
    return true;
  }

  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::thread worker_;
  NemuCtrlModel model_;
  TileLinkMemory memory_;
  std::string library_path_;
  std::vector<uint8_t> image_;
  std::vector<std::vector<NemuCtrlMemoryRow>> pending_stores_;

  NemuCtrlEvent event_;
  AmuCtrl event_command_;
  std::vector<NemuCtrlMemoryRow> event_rows_;
  bool event_active_ = false;
  bool event_prepared_ = false;
  bool event_accepted_ = false;
  bool event_complete_ = false;
  bool stopping_ = false;
  bool done_ = false;
  bool passed_ = false;
  std::string message_;

  uint64_t cycles_ = 0;
  uint64_t accepted_operations_ = 0;
  uint64_t command_wait_ = 0;
  uint64_t release_wait_ = 0;
  uint64_t store_wait_ = 0;
  uint64_t command_timeout_ = 4096;
  uint64_t release_timeout_ = 10000;
  uint64_t mrelease_pulse_count_ = 0;
  uint64_t release_pulse_start_ = 0;
  uint32_t release_mask_ = 0;

  TileLinkD driven_d_response_;
  std::deque<MatrixResponse> matrix_scheduled_;
  MatrixResponse matrix_response_;
  bool matrix_active_ = false;
};

Runner runner;

}  // namespace

extern "C" void cute_vcs_init(const char* workload_path,
                                const char* nemu_ctrl_path) {
  runner.initialize(workload_path, nemu_ctrl_path);
}

extern "C" void cute_vcs_drive(
    svLogic* reset, svLogic* ctrl_reset, svLogic* amu_valid,
    svLogicVecVal* amu_op, svLogicVecVal* amu_data, svLogic* matrix_valid,
    svLogicVecVal* matrix_source, svLogicVecVal* matrix_data,
    svLogicVecVal* matrix_channel, svLogic* a_ready, svLogic* d_valid,
    svLogicVecVal* d_opcode, svLogicVecVal* d_param, svLogicVecVal* d_size,
    svLogicVecVal* d_source, svLogicVecVal* d_ame_index, svLogic* d_sink,
    svLogic* d_denied, svLogicVecVal* d_data, svLogic* d_corrupt) {
  runner.drive(reset, ctrl_reset, amu_valid, amu_op, amu_data, matrix_valid,
               matrix_source, matrix_data, matrix_channel, a_ready, d_valid,
               d_opcode, d_param, d_size, d_source, d_ame_index, d_sink,
               d_denied, d_data, d_corrupt);
}

extern "C" void cute_vcs_observe(
    svLogic amu_ready, svLogic mrelease_valid,
    const svLogicVecVal* mrelease, svLogic matrix_ready, svLogic task_busy,
    svLogic a_valid, const svLogicVecVal* a_opcode,
    const svLogicVecVal* a_param, const svLogicVecVal* a_size,
    const svLogicVecVal* a_source, const svLogicVecVal* a_address,
    const svLogicVecVal* a_ame_index, const svLogicVecVal* a_matrix,
    const svLogicVecVal* a_mask, const svLogicVecVal* a_data,
    svLogic a_corrupt, svLogic d_ready) {
  runner.observe(amu_ready, mrelease_valid, mrelease, matrix_ready, task_busy,
                 a_valid, a_opcode, a_param, a_size, a_source, a_address,
                 a_ame_index, a_matrix, a_mask, a_data, a_corrupt, d_ready);
}

extern "C" unsigned char cute_vcs_done() { return runner.done() ? 1 : 0; }

extern "C" unsigned char cute_vcs_passed() {
  return runner.passed() ? 1 : 0;
}

extern "C" const char* cute_vcs_message() {
  static std::string message;
  message = runner.message();
  return message.c_str();
}
