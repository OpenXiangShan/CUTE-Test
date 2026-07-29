#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "svdpi.h"

#include <nlohmann/json.hpp>

namespace {

using json = nlohmann::json;

const uint8_t kPutFullData = 0;
const uint8_t kPutPartialData = 1;
const uint8_t kGet = 4;
const uint8_t kAccessAck = 0;
const uint8_t kAccessAckData = 1;
const uint64_t kResetCycles = 5;
const size_t kBeatBytes = 32;

struct AmuCommand {
  uint8_t op = 0;
  std::array<uint32_t, 5> data{};
};

struct MemoryInit {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

struct Completion {
  uint32_t release_mask = 0;
  uint64_t timeout = 0;
  bool task_idle = true;
};

struct TestCase {
  std::string name;
  std::vector<MemoryInit> memory_init;
  std::vector<AmuCommand> operations;
  uint64_t command_timeout = 64;
  uint64_t drain_cycles = 0;
  uint64_t response_latency = 0;
  uint64_t response_source_delay = 0;
  bool has_expected_release = false;
  uint32_t expected_release = 0;
  bool has_completion = false;
  Completion completion;
};

struct Response {
  uint8_t opcode = 0;
  uint8_t param = 0;
  uint8_t size = 0;
  uint8_t source = 0;
  uint64_t ready_cycle = 0;
  std::array<uint32_t, 8> data{};
};

struct WriteTransaction {
  uint8_t opcode = 0;
  uint8_t size = 0;
  uint8_t source = 0;
  uint64_t address = 0;
  size_t beat = 0;
  size_t beats = 0;
};

uint64_t as_u64(const json& value, const char* field) {
  if (value.is_number_unsigned()) return value.get<uint64_t>();
  if (value.is_number_integer()) {
    const int64_t parsed = value.get<int64_t>();
    if (parsed >= 0) return static_cast<uint64_t>(parsed);
  }
  if (value.is_string()) {
    const std::string text = value.get<std::string>();
    size_t consumed = 0;
    const uint64_t parsed = std::stoull(text, &consumed, 0);
    if (consumed == text.size()) return parsed;
  }
  throw std::runtime_error(std::string("invalid unsigned value for ") + field);
}

uint64_t optional_u64(const json& object, const char* key,
                      uint64_t default_value) {
  const json::const_iterator found = object.find(key);
  return found == object.end() ? default_value : as_u64(*found, key);
}

bool optional_bool(const json& object, const char* key, bool default_value) {
  const json::const_iterator found = object.find(key);
  if (found == object.end()) return default_value;
  if (!found->is_boolean()) {
    throw std::runtime_error(std::string("invalid boolean value for ") + key);
  }
  return found->get<bool>();
}

void set_field(std::array<uint32_t, 5>* words, unsigned offset,
               unsigned width, uint64_t value) {
  for (unsigned bit = 0; bit < width; ++bit) {
    if (((value >> bit) & 1u) == 0) continue;
    const unsigned absolute = offset + bit;
    (*words)[absolute / 32] |= uint32_t{1} << (absolute % 32);
  }
}

AmuCommand make_release(uint8_t sync_read) {
  AmuCommand command;
  command.op = 2;
  set_field(&command.data, 0, 5, sync_read);
  return command;
}

AmuCommand make_mzero(uint8_t matrix) {
  AmuCommand command;
  command.op = 3;
  set_field(&command.data, 0, 9, 0x1b8);
  set_field(&command.data, 9, 4, matrix);
  return command;
}

AmuCommand parse_lsu(const json& operation) {
  AmuCommand command;
  command.op = 1;
  const std::string target = operation.at("target").get<std::string>();
  const uint64_t element_width = optional_u64(operation, "element_width", 0);
  const uint64_t columns = optional_u64(operation, "columns", 64);
  const uint64_t rows = optional_u64(operation, "rows", 128);
  const uint64_t stride = optional_u64(operation, "stride", 32);
  const uint64_t address = as_u64(operation.at("address"), "address");
  const uint64_t matrix = as_u64(operation.at("matrix"), "matrix");
  set_field(&command.data, 0, 3, element_width);
  set_field(&command.data, 3, 9, columns);
  set_field(&command.data, 12, 9, rows);
  set_field(&command.data, 21, 48, stride);
  set_field(&command.data, 69, 48, address);
  set_field(&command.data, 117, 1, target == "b");
  set_field(&command.data, 118, 1, target == "a");
  set_field(&command.data, 119, 1, target == "acc");
  set_field(&command.data, 120, 1, optional_bool(operation, "transpose", false));
  set_field(&command.data, 121, 1, optional_bool(operation, "store", false));
  set_field(&command.data, 122, 4, matrix);
  return command;
}

AmuCommand parse_mma(const json& operation) {
  AmuCommand command;
  command.op = 0;
  set_field(&command.data, 0, 1, optional_bool(operation, "is_fp", false));
  set_field(&command.data, 1, 3, optional_u64(operation, "destination_type", 0));
  set_field(&command.data, 4, 3, optional_u64(operation, "source_a_type", 0));
  set_field(&command.data, 7, 3, optional_u64(operation, "source_b_type", 0));
  set_field(&command.data, 10, 9, optional_u64(operation, "k", 64));
  set_field(&command.data, 19, 9, optional_u64(operation, "n", 128));
  set_field(&command.data, 28, 9, optional_u64(operation, "m", 128));
  set_field(&command.data, 37, 4, as_u64(operation.at("source_b"), "source_b"));
  set_field(&command.data, 41, 4, as_u64(operation.at("source_a"), "source_a"));
  set_field(&command.data, 45, 1, optional_bool(operation, "saturate", false));
  set_field(&command.data, 46, 4,
            as_u64(operation.at("destination"), "destination"));
  set_field(&command.data, 50, 3, optional_u64(operation, "rounding_mode", 0));
  return command;
}

AmuCommand parse_operation(const json& operation) {
  const std::string type = operation.at("type").get<std::string>();
  if (type == "release") {
    return make_release(static_cast<uint8_t>(
        as_u64(operation.at("sync_read"), "sync_read")));
  }
  if (type == "mzero") {
    return make_mzero(static_cast<uint8_t>(as_u64(operation.at("matrix"), "matrix")));
  }
  if (type == "lsu") return parse_lsu(operation);
  if (type == "mma") return parse_mma(operation);
  if (type == "raw_amu_ctrl") {
    AmuCommand command;
    command.op = static_cast<uint8_t>(as_u64(operation.at("op"), "op"));
    const json& words = operation.at("words");
    if (!words.is_array() || words.size() != command.data.size()) {
      throw std::runtime_error("raw_amu_ctrl.words must contain five words");
    }
    for (size_t index = 0; index < command.data.size(); ++index) {
      command.data[index] = static_cast<uint32_t>(as_u64(words[index], "words"));
    }
    return command;
  }
  throw std::runtime_error("unsupported sequence operation: " + type);
}

TestCase load_case(const char* path) {
  std::ifstream input(path);
  if (!input) throw std::runtime_error(std::string("cannot open case ") + path);
  json root;
  input >> root;

  TestCase result;
  result.name = root.at("name").get<std::string>();
  result.command_timeout = optional_u64(root, "command_timeout", 64);
  result.response_latency = optional_u64(root, "memory_response_latency", 0);
  result.response_source_delay =
      optional_u64(root, "memory_response_source_delay", 0);
  const bool has_drain = root.find("drain_cycles") != root.end();
  result.drain_cycles = optional_u64(root, "drain_cycles", 0);
  if (root.find("expect_release_mask") != root.end()) {
    result.has_expected_release = true;
    result.expected_release = static_cast<uint32_t>(
        as_u64(root.at("expect_release_mask"), "expect_release_mask"));
  }
  if (root.find("completion") != root.end()) {
    const json& completion = root.at("completion");
    result.has_completion = true;
    result.completion.release_mask = static_cast<uint32_t>(
        as_u64(completion.at("release_mask"), "completion.release_mask"));
    result.completion.timeout = as_u64(completion.at("timeout"), "completion.timeout");
    result.completion.task_idle = optional_bool(completion, "task_idle", true);
  } else if (!has_drain) {
    result.drain_cycles = 128;
  }

  const json::const_iterator memory_init = root.find("memory_init");
  if (memory_init != root.end()) {
    for (json::const_iterator it = memory_init->begin(); it != memory_init->end(); ++it) {
      MemoryInit entry;
      entry.address = as_u64(it->at("address"), "memory_init.address");
      const json::const_iterator bytes = it->find("bytes");
      if (bytes != it->end()) {
        for (json::const_iterator byte = bytes->begin(); byte != bytes->end(); ++byte) {
          entry.bytes.push_back(static_cast<uint8_t>(as_u64(*byte, "memory_init.bytes")));
        }
      } else {
        const json& pattern = it->at("pattern");
        const uint64_t size = as_u64(it->at("size"), "memory_init.size");
        if (pattern.empty() || size == 0) {
          throw std::runtime_error("memory initializer pattern and size must be non-empty");
        }
        entry.bytes.reserve(static_cast<size_t>(size));
        for (uint64_t index = 0; index < size; ++index) {
          entry.bytes.push_back(static_cast<uint8_t>(
              as_u64(pattern[static_cast<size_t>(index % pattern.size())],
                     "memory_init.pattern")));
        }
      }
      result.memory_init.push_back(entry);
    }
  }

  const json& operations = root.at("operations");
  if (!operations.is_array() || operations.empty()) {
    throw std::runtime_error("case has no operations");
  }
  for (json::const_iterator it = operations.begin(); it != operations.end(); ++it) {
    result.operations.push_back(parse_operation(*it));
  }
  return result;
}

size_t transfer_beats(uint8_t size) {
  return size <= 5 ? 1u : size_t{1} << (size - 5);
}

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
      test_ = load_case(path);
      for (size_t index = 0; index < test_.memory_init.size(); ++index) {
        const MemoryInit& entry = test_.memory_init[index];
        for (size_t byte = 0; byte < entry.bytes.size(); ++byte) {
          memory_[entry.address + byte] = entry.bytes[byte];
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

    if (!has_driven_response_) {
      for (size_t index = 0; index < responses_.size(); ++index) {
        if (responses_[index].ready_cycle <= memory_cycle_) {
          driven_response_ = index;
          has_driven_response_ = true;
          break;
        }
      }
    }
    if (!has_driven_response_) {
      put_scalar(d_valid, false);
      put_vector(d_opcode, 1, nullptr, 0);
      put_vector(d_param, 1, nullptr, 0);
      put_vector(d_size, 1, nullptr, 0);
      put_vector(d_source, 1, nullptr, 0);
      put_scalar(d_sink, false);
      put_scalar(d_denied, false);
      put_vector(d_data, 8, nullptr, 0);
      put_scalar(d_corrupt, false);
      return;
    }

    const Response& response = responses_[driven_response_];
    const uint32_t opcode = response.opcode;
    const uint32_t param = response.param;
    const uint32_t size = response.size;
    const uint32_t source = response.source;
    put_scalar(d_valid, true);
    put_vector(d_opcode, 1, &opcode, 1);
    put_vector(d_param, 1, &param, 1);
    put_vector(d_size, 1, &size, 1);
    put_vector(d_source, 1, &source, 1);
    put_scalar(d_sink, false);
    put_scalar(d_denied, false);
    put_vector(d_data, 8, response.data.data(), response.data.size());
    put_scalar(d_corrupt, false);
  }

  void observe(svLogic amu_ready, svLogic mrelease_valid,
               const svLogicVecVal* mrelease, svLogic /*matrix_ready*/,
               svLogic task_busy, svLogic a_valid,
               const svLogicVecVal* a_opcode, const svLogicVecVal* /*a_param*/,
               const svLogicVecVal* a_size, const svLogicVecVal* a_source,
               const svLogicVecVal* a_address, const svLogicVecVal* a_mask,
               const svLogicVecVal* a_data, svLogic /*a_corrupt*/,
               svLogic d_ready) {
    if (done_) return;
    ++cycles_;
    if (is_one(mrelease_valid)) {
      release_mask_ |= static_cast<uint32_t>(get_vector(mrelease, 1));
    }
    observe_memory(a_valid, a_opcode, a_size, a_source, a_address, a_mask,
                   a_data, d_ready);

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
      task_busy_seen_ = task_busy_seen_ || is_one(task_busy);
      const bool release_seen =
          (release_mask_ & test_.completion.release_mask) == test_.completion.release_mask;
      const bool idle = !test_.completion.task_idle ||
                        (task_busy_seen_ && !is_one(task_busy));
      if (release_seen && idle) {
        begin_drain();
      } else if (++completion_wait_ >= test_.completion.timeout) {
        std::ostringstream message;
        message << "completion mask 0x" << std::hex << test_.completion.release_mask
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
    test_ = TestCase{};
    memory_.clear();
    responses_.clear();
    write_active_ = false;
    has_driven_response_ = false;
    amu_pending_ = false;
    phase_ = Phase::kReset;
    reset_remaining_ = kResetCycles;
    operation_index_ = 0;
    command_wait_ = 0;
    completion_wait_ = 0;
    drain_remaining_ = 0;
    cycles_ = 0;
    memory_cycle_ = 0;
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
    current_command_ = test_.operations[operation_index_];
    amu_pending_ = true;
    command_wait_ = 0;
  }

  void begin_after_issue(svLogic task_busy) {
    if (test_.has_completion) {
      phase_ = Phase::kCompletion;
      task_busy_seen_ = !test_.completion.task_idle || is_one(task_busy);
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

  uint8_t read_byte(uint64_t address) const {
    std::map<uint64_t, uint8_t>::const_iterator found = memory_.find(address);
    return found == memory_.end() ? 0 : found->second;
  }

  void observe_memory(svLogic a_valid, const svLogicVecVal* a_opcode,
                      const svLogicVecVal* a_size, const svLogicVecVal* a_source,
                      const svLogicVecVal* a_address, const svLogicVecVal* a_mask,
                      const svLogicVecVal* a_data, svLogic d_ready) {
    ++memory_cycle_;
    if (has_driven_response_ && is_one(d_ready)) {
      responses_.erase(responses_.begin() + static_cast<std::ptrdiff_t>(driven_response_));
      has_driven_response_ = false;
    }
    if (!is_one(a_valid)) return;

    const uint8_t opcode = static_cast<uint8_t>(get_vector(a_opcode, 1));
    const uint8_t size = static_cast<uint8_t>(get_vector(a_size, 1));
    const uint8_t source = static_cast<uint8_t>(get_vector(a_source, 1));
    const uint64_t address = get_vector(a_address, 2);
    Response response;
    response.size = size;
    response.source = source;
    response.ready_cycle = memory_cycle_ + test_.response_latency +
                           source * test_.response_source_delay;

    if (opcode == kGet) {
      for (size_t beat = 0; beat < transfer_beats(size); ++beat) {
        Response data_response = response;
        data_response.opcode = kAccessAckData;
        for (size_t byte = 0; byte < kBeatBytes; ++byte) {
          data_response.data[byte / 4] |= static_cast<uint32_t>(
              read_byte(address + beat * kBeatBytes + byte)) << ((byte % 4) * 8);
        }
        responses_.push_back(data_response);
      }
      return;
    }

    if (opcode != kPutFullData && opcode != kPutPartialData) {
      fail("unsupported TileLink A opcode " + std::to_string(opcode));
      return;
    }
    if (!write_active_) {
      write_.opcode = opcode;
      write_.size = size;
      write_.source = source;
      write_.address = address;
      write_.beat = 0;
      write_.beats = transfer_beats(size);
      write_active_ = true;
    }
    if (write_.opcode != opcode || write_.size != size ||
        write_.source != source || write_.address != address) {
      fail("TileLink multibeat Put changed metadata before its final beat");
      write_active_ = false;
      return;
    }
    const uint32_t mask = static_cast<uint32_t>(get_vector(a_mask, 1));
    for (size_t byte = 0; byte < kBeatBytes; ++byte) {
      if (opcode == kPutFullData || ((mask >> byte) & 1u)) {
        const uint64_t word = get_vector(a_data + byte / 4, 1);
        memory_[address + write_.beat * kBeatBytes + byte] =
            static_cast<uint8_t>(word >> ((byte % 4) * 8));
      }
    }
    if (++write_.beat == write_.beats) {
      response.opcode = kAccessAck;
      responses_.push_back(response);
      write_active_ = false;
    }
  }

  void finish() {
    if (test_.has_expected_release &&
        (release_mask_ & test_.expected_release) != test_.expected_release) {
      std::ostringstream message;
      message << "release mask mismatch: expected 0x" << std::hex
              << test_.expected_release << ", observed 0x" << release_mask_;
      fail(message.str());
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

  TestCase test_;
  std::map<uint64_t, uint8_t> memory_;
  std::deque<Response> responses_;
  WriteTransaction write_;
  bool write_active_ = false;
  size_t driven_response_ = 0;
  bool has_driven_response_ = false;
  AmuCommand current_command_;
  bool amu_pending_ = false;
  Phase phase_ = Phase::kReset;
  uint64_t reset_remaining_ = kResetCycles;
  size_t operation_index_ = 0;
  uint64_t command_wait_ = 0;
  uint64_t completion_wait_ = 0;
  uint64_t drain_remaining_ = 0;
  uint64_t cycles_ = 0;
  uint64_t memory_cycle_ = 0;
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
