#include "cute_verification/sequence.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <sstream>
#include <utility>

#include <nlohmann/json.hpp>

#include "cute_verification/cute_emu.h"

namespace cute::verification {
namespace {

using json = nlohmann::json;

void set_field(std::array<uint32_t, 5>& words, unsigned offset,
               unsigned width, uint64_t value) {
  for (unsigned bit = 0; bit < width; ++bit) {
    const unsigned absolute = offset + bit;
    const unsigned word = absolute / 32;
    const unsigned lane = absolute % 32;
    if ((value >> bit) & 1u) words[word] |= 1u << lane;
  }
}

[[noreturn]] void schema_error(const std::string& path,
                               const std::string& message) {
  throw SequenceParseError(path + ": " + message);
}

void require_object(const json& value, const std::string& path) {
  if (!value.is_object()) schema_error(path, "must be an object");
}

void check_keys(const json& value, const std::string& path,
                std::initializer_list<const char*> allowed) {
  require_object(value, path);
  for (auto it = value.begin(); it != value.end(); ++it) {
    const bool known = std::any_of(
        allowed.begin(), allowed.end(),
        [&it](const char* key) { return it.key() == key; });
    if (!known) schema_error(path + "." + it.key(), "is not a supported field");
  }
}

const json& required(const json& value, const char* key,
                     const std::string& path) {
  const auto it = value.find(key);
  if (it == value.end()) schema_error(path, std::string("missing required field '") + key + "'");
  return *it;
}

uint64_t parse_unsigned(const json& value, const std::string& path,
                        uint64_t maximum = std::numeric_limits<uint64_t>::max()) {
  uint64_t parsed = 0;
  if (value.is_number_unsigned()) {
    parsed = value.get<uint64_t>();
  } else if (value.is_number_integer()) {
    const int64_t signed_value = value.get<int64_t>();
    if (signed_value < 0) schema_error(path, "must be a non-negative integer");
    parsed = static_cast<uint64_t>(signed_value);
  } else if (value.is_string()) {
    const std::string text = value.get<std::string>();
    if (text.empty()) schema_error(path, "must not be empty");
    if (text.front() == '-') schema_error(path, "must be a non-negative integer");
    char* end = nullptr;
    errno = 0;
    parsed = std::strtoull(text.c_str(), &end, 0);
    if (errno == ERANGE || end == text.c_str() || *end != '\0') {
      schema_error(path, "must be an unsigned integer or a 0x-prefixed string");
    }
  } else {
    schema_error(path, "must be an unsigned integer or a 0x-prefixed string");
  }
  if (parsed > maximum) schema_error(path, "is out of range");
  return parsed;
}

bool parse_bool(const json& value, const std::string& path) {
  if (!value.is_boolean()) schema_error(path, "must be a boolean");
  return value.get<bool>();
}

std::string parse_string(const json& value, const std::string& path) {
  if (!value.is_string()) schema_error(path, "must be a string");
  return value.get<std::string>();
}

template <typename T>
T optional_unsigned(const json& object, const char* key, const std::string& path,
                    T default_value, uint64_t maximum) {
  const auto it = object.find(key);
  if (it == object.end()) return default_value;
  return static_cast<T>(parse_unsigned(*it, path + "." + key, maximum));
}

bool optional_bool(const json& object, const char* key, const std::string& path,
                   bool default_value) {
  const auto it = object.find(key);
  return it == object.end() ? default_value : parse_bool(*it, path + "." + key);
}

std::string optional_label(const json& object, const std::string& path) {
  const auto it = object.find("label");
  return it == object.end() ? std::string{} : parse_string(*it, path + ".label");
}

LsuOperation::Target parse_target(const json& value, const std::string& path) {
  const std::string target = parse_string(value, path);
  if (target == "a") return LsuOperation::Target::kA;
  if (target == "b") return LsuOperation::Target::kB;
  if (target == "acc") return LsuOperation::Target::kAcc;
  schema_error(path, "must be one of 'a', 'b', or 'acc'");
}

SequenceOperation parse_lsu(const json& value, const std::string& path) {
  check_keys(value, path,
             {"type", "label", "store", "target", "matrix", "address",
              "rows", "columns", "stride", "element_width", "transpose"});
  LsuOperation operation;
  operation.store = optional_bool(value, "store", path, false);
  operation.transpose = optional_bool(value, "transpose", path, false);
  operation.target = parse_target(required(value, "target", path), path + ".target");
  operation.matrix = static_cast<uint8_t>(
      parse_unsigned(required(value, "matrix", path), path + ".matrix", 15));
  operation.address = parse_unsigned(required(value, "address", path), path + ".address",
                                     (uint64_t{1} << 48) - 1);
  operation.rows = optional_unsigned<uint16_t>(value, "rows", path, 128, 511);
  operation.columns = optional_unsigned<uint16_t>(value, "columns", path, 64, 511);
  operation.stride = optional_unsigned<uint64_t>(value, "stride", path, 32,
                                                 (uint64_t{1} << 48) - 1);
  operation.element_width = optional_unsigned<uint8_t>(value, "element_width", path, 0, 7);
  return {optional_label(value, path), make_lsu(operation)};
}

SequenceOperation parse_mma(const json& value, const std::string& path) {
  check_keys(value, path,
             {"type", "label", "source_a", "source_b", "destination", "m", "n",
              "k", "source_a_type", "source_b_type", "destination_type", "is_fp",
              "saturate", "rounding_mode"});
  MmaOperation operation;
  operation.source_a = static_cast<uint8_t>(
      parse_unsigned(required(value, "source_a", path), path + ".source_a", 15));
  operation.source_b = static_cast<uint8_t>(
      parse_unsigned(required(value, "source_b", path), path + ".source_b", 15));
  operation.destination = static_cast<uint8_t>(
      parse_unsigned(required(value, "destination", path), path + ".destination", 15));
  operation.m = optional_unsigned<uint16_t>(value, "m", path, 128, 511);
  operation.n = optional_unsigned<uint16_t>(value, "n", path, 128, 511);
  operation.k = optional_unsigned<uint16_t>(value, "k", path, 64, 511);
  operation.source_a_type = optional_unsigned<uint8_t>(value, "source_a_type", path, 0, 7);
  operation.source_b_type = optional_unsigned<uint8_t>(value, "source_b_type", path, 0, 7);
  operation.destination_type = optional_unsigned<uint8_t>(value, "destination_type", path, 0, 7);
  operation.is_fp = optional_bool(value, "is_fp", path, false);
  operation.saturate = optional_bool(value, "saturate", path, false);
  operation.rounding_mode = optional_unsigned<uint8_t>(value, "rounding_mode", path, 0, 7);
  return {optional_label(value, path), make_mma(operation)};
}

SequenceOperation parse_mzero(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "matrix"});
  const uint8_t matrix = static_cast<uint8_t>(
      parse_unsigned(required(value, "matrix", path), path + ".matrix", 15));
  return {optional_label(value, path), make_mzero(matrix)};
}

SequenceOperation parse_release(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "sync_read"});
  const uint8_t sync_read = static_cast<uint8_t>(
      parse_unsigned(required(value, "sync_read", path), path + ".sync_read", 31));
  return {optional_label(value, path), make_release(sync_read)};
}

SequenceOperation parse_raw_amu_ctrl(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "op", "words"});
  AmuCtrl command;
  command.op = static_cast<uint8_t>(
      parse_unsigned(required(value, "op", path), path + ".op", 3));
  const json& words = required(value, "words", path);
  if (!words.is_array() || words.size() != command.data.size()) {
    schema_error(path + ".words", "must be an array of exactly five 32-bit words");
  }
  for (size_t index = 0; index < command.data.size(); ++index) {
    command.data[index] = static_cast<uint32_t>(
        parse_unsigned(words[index], path + ".words[" + std::to_string(index) + "]",
                       std::numeric_limits<uint32_t>::max()));
  }
  return {optional_label(value, path), command};
}

SequenceOperation parse_operation(const json& value, const std::string& path) {
  require_object(value, path);
  const std::string type = parse_string(required(value, "type", path), path + ".type");
  if (type == "lsu") return parse_lsu(value, path);
  if (type == "mma") return parse_mma(value, path);
  if (type == "mzero") return parse_mzero(value, path);
  if (type == "release") return parse_release(value, path);
  if (type == "raw_amu_ctrl") return parse_raw_amu_ctrl(value, path);
  schema_error(path + ".type", "must be one of 'lsu', 'mma', 'mzero', 'release', or 'raw_amu_ctrl'");
}

uint32_t capture_release(CuteEmu& emu) {
  uint32_t mask = emu.agent().observed_mrelease_mask();
  if (emu.agent().mrelease_valid()) mask |= emu.agent().mrelease_mask();
  return mask;
}

}  // namespace

AmuCtrl make_release(uint8_t sync_read) {
  AmuCtrl command;
  command.op = 2;
  set_field(command.data, 0, 5, sync_read);
  return command;
}

AmuCtrl make_lsu(const LsuOperation& operation) {
  AmuCtrl command;
  command.op = 1;
  set_field(command.data, 0, 3, operation.element_width);
  set_field(command.data, 3, 9, operation.columns);
  set_field(command.data, 12, 9, operation.rows);
  set_field(command.data, 21, 48, operation.stride);
  set_field(command.data, 69, 48, operation.address);
  set_field(command.data, 117, 1, operation.target == LsuOperation::Target::kB);
  set_field(command.data, 118, 1, operation.target == LsuOperation::Target::kA);
  set_field(command.data, 119, 1, operation.target == LsuOperation::Target::kAcc);
  set_field(command.data, 120, 1, operation.transpose);
  set_field(command.data, 121, 1, operation.store);
  set_field(command.data, 122, 4, operation.matrix);
  return command;
}

AmuCtrl make_mzero(uint8_t matrix) {
  AmuCtrl command;
  command.op = 3;
  set_field(command.data, 0, 9, 0x1b8);
  set_field(command.data, 9, 4, matrix);
  return command;
}

AmuCtrl make_mma(const MmaOperation& operation) {
  AmuCtrl command;
  command.op = 0;
  set_field(command.data, 0, 1, operation.is_fp);
  set_field(command.data, 1, 3, operation.destination_type);
  set_field(command.data, 4, 3, operation.source_a_type);
  set_field(command.data, 7, 3, operation.source_b_type);
  set_field(command.data, 10, 9, operation.k);
  set_field(command.data, 19, 9, operation.n);
  set_field(command.data, 28, 9, operation.m);
  set_field(command.data, 37, 4, operation.source_b);
  set_field(command.data, 41, 4, operation.source_a);
  set_field(command.data, 45, 1, operation.saturate);
  set_field(command.data, 46, 4, operation.destination);
  set_field(command.data, 50, 3, operation.rounding_mode);
  return command;
}

Sequence load_sequence_json(const std::string& file_path) {
  std::ifstream input(file_path);
  if (!input) throw SequenceParseError(file_path + ": cannot open file");

  json root;
  try {
    input >> root;
  } catch (const json::parse_error& error) {
    throw SequenceParseError(file_path + ": invalid JSON: " + error.what());
  }

  check_keys(root, file_path,
             {"version", "name", "memory_init", "command_timeout", "drain_cycles",
              "memory_response_latency", "memory_response_source_delay",
              "expect_release_mask", "completion", "operations"});
  if (parse_unsigned(required(root, "version", file_path), file_path + ".version") != 1) {
    schema_error(file_path + ".version", "must be 1");
  }

  Sequence sequence;
  sequence.name = parse_string(required(root, "name", file_path), file_path + ".name");
  if (sequence.name.empty()) schema_error(file_path + ".name", "must not be empty");
  sequence.command_timeout = optional_unsigned<uint64_t>(root, "command_timeout", file_path, 64,
                                                         std::numeric_limits<uint64_t>::max());
  const bool has_explicit_drain = root.contains("drain_cycles");
  sequence.drain_cycles = optional_unsigned<uint64_t>(root, "drain_cycles", file_path, 0,
                                                      std::numeric_limits<uint64_t>::max());
  sequence.memory_response_latency = optional_unsigned<uint64_t>(
      root, "memory_response_latency", file_path, 0, 1000000);
  sequence.memory_response_source_delay = optional_unsigned<uint64_t>(
      root, "memory_response_source_delay", file_path, 0, 1000000);
  if (sequence.command_timeout == 0) schema_error(file_path + ".command_timeout", "must be greater than zero");
  if (root.contains("expect_release_mask")) {
    sequence.expect_release_mask = static_cast<uint32_t>(
        parse_unsigned(root.at("expect_release_mask"), file_path + ".expect_release_mask",
                       std::numeric_limits<uint32_t>::max()));
  }
  if (root.contains("completion")) {
    const json& completion = root.at("completion");
    const std::string path = file_path + ".completion";
    check_keys(completion, path, {"release_mask", "timeout", "task_idle"});
    SequenceCompletion parsed;
    parsed.release_mask = static_cast<uint32_t>(
        parse_unsigned(required(completion, "release_mask", path), path + ".release_mask",
                       std::numeric_limits<uint32_t>::max()));
    parsed.timeout = parse_unsigned(required(completion, "timeout", path), path + ".timeout");
    parsed.task_idle = optional_bool(completion, "task_idle", path, true);
    if (parsed.release_mask == 0) schema_error(path + ".release_mask", "must be non-zero");
    if (parsed.timeout == 0) schema_error(path + ".timeout", "must be greater than zero");
    sequence.completion = parsed;
  }
  if (!has_explicit_drain && !sequence.completion) {
    // Legacy sequences without an observable completion fence still need a
    // bounded run period. Completion-driven sequences stop at the fence.
    sequence.drain_cycles = 128;
  }

  if (root.contains("memory_init")) {
    const json& memory_init = root.at("memory_init");
    if (!memory_init.is_array()) schema_error(file_path + ".memory_init", "must be an array");
    for (size_t index = 0; index < memory_init.size(); ++index) {
      const std::string path = file_path + ".memory_init[" + std::to_string(index) + "]";
      const json& initializer = memory_init[index];
      check_keys(initializer, path, {"address", "bytes", "pattern", "size"});
      SequenceMemoryInit entry;
      entry.address = parse_unsigned(required(initializer, "address", path), path + ".address");
      const bool has_bytes = initializer.contains("bytes");
      const bool has_pattern = initializer.contains("pattern");
      if (has_bytes == has_pattern) {
        schema_error(path, "must contain exactly one of 'bytes' or 'pattern'");
      }
      if (has_bytes) {
        if (initializer.contains("size")) {
          schema_error(path + ".size", "is only valid with 'pattern'");
        }
        const json& bytes = initializer.at("bytes");
        if (!bytes.is_array()) schema_error(path + ".bytes", "must be an array");
        for (size_t byte_index = 0; byte_index < bytes.size(); ++byte_index) {
          entry.bytes.push_back(static_cast<uint8_t>(parse_unsigned(
              bytes[byte_index], path + ".bytes[" + std::to_string(byte_index) + "]", 255)));
        }
      } else {
        const json& pattern = initializer.at("pattern");
        if (!pattern.is_array() || pattern.empty()) {
          schema_error(path + ".pattern", "must be a non-empty byte array");
        }
        std::vector<uint8_t> parsed_pattern;
        for (size_t byte_index = 0; byte_index < pattern.size(); ++byte_index) {
          parsed_pattern.push_back(static_cast<uint8_t>(parse_unsigned(
              pattern[byte_index], path + ".pattern[" + std::to_string(byte_index) + "]", 255)));
        }
        constexpr uint64_t kMaximumPatternExpansion = 16 * 1024 * 1024;
        const uint64_t size = parse_unsigned(required(initializer, "size", path),
                                             path + ".size", kMaximumPatternExpansion);
        if (size == 0) schema_error(path + ".size", "must be greater than zero");
        entry.bytes.reserve(static_cast<size_t>(size));
        for (uint64_t byte_index = 0; byte_index < size; ++byte_index) {
          entry.bytes.push_back(parsed_pattern[byte_index % parsed_pattern.size()]);
        }
      }
      sequence.memory_init.push_back(std::move(entry));
    }
  }

  const json& operations = required(root, "operations", file_path);
  if (!operations.is_array() || operations.empty()) {
    schema_error(file_path + ".operations", "must be a non-empty array");
  }
  for (size_t index = 0; index < operations.size(); ++index) {
    sequence.operations.push_back(
        parse_operation(operations[index], file_path + ".operations[" + std::to_string(index) + "]"));
  }
  return sequence;
}

SequenceResult SequenceExecutor::run(CuteEmu& emu, const Sequence& sequence) const {
  SequenceResult result;
  emu.memory().set_response_latency(sequence.memory_response_latency);
  emu.memory().set_response_source_delay(sequence.memory_response_source_delay);
  for (const auto& initializer : sequence.memory_init) {
    emu.memory().load(initializer.address, initializer.bytes);
  }

  emu.reset();
  bool task_busy_seen = emu.agent().task_busy();
  for (size_t index = 0; index < sequence.operations.size(); ++index) {
    const auto& operation = sequence.operations[index];
    const std::string step = operation.label.empty()
                                 ? "operation " + std::to_string(index)
                                 : "operation " + std::to_string(index) + " ('" + operation.label + "')";
    if (!emu.agent().send_amu_ctrl(operation.command)) {
      result.passed = false;
      result.message = step + " could not be queued at cycle " + std::to_string(emu.cycle_count());
      result.cycle_count = emu.cycle_count();
      return result;
    }

    bool accepted = false;
    for (uint64_t cycle = 0; cycle < sequence.command_timeout; ++cycle) {
      result.release_mask |= capture_release(emu);
      if (!emu.agent().has_pending_amu_ctrl()) {
        accepted = true;
        break;
      }
      emu.cycle();
      task_busy_seen = task_busy_seen || emu.agent().task_busy();
      result.release_mask |= capture_release(emu);
      if (!emu.error().empty()) {
        result.passed = false;
        result.message = step + " failed at cycle " + std::to_string(emu.cycle_count()) + ": " + emu.error();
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
  }

  if (sequence.completion) {
    const auto& completion = *sequence.completion;
    task_busy_seen = task_busy_seen || !completion.task_idle;
    bool completed = false;
    for (uint64_t cycle = 0; !completed && cycle < completion.timeout; ++cycle) {
      emu.cycle();
      result.release_mask |= capture_release(emu);
      if (!emu.error().empty()) {
        result.passed = false;
        result.message = "completion wait failed at cycle " +
                         std::to_string(emu.cycle_count()) + ": " + emu.error();
        result.cycle_count = emu.cycle_count();
        return result;
      }
      task_busy_seen = task_busy_seen || emu.agent().task_busy();
      const bool release_seen = (result.release_mask & completion.release_mask) ==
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
              << " cycles (observed 0x" << std::hex << result.release_mask
              << ", task busy seen " << std::boolalpha << task_busy_seen
              << ", task busy now " << emu.agent().task_busy() << ')';
      result.passed = false;
      result.message = message.str();
      result.cycle_count = emu.cycle_count();
      return result;
    }
  }

  for (uint64_t cycle = 0; cycle < sequence.drain_cycles; ++cycle) {
    result.release_mask |= capture_release(emu);
    emu.cycle();
    result.release_mask |= capture_release(emu);
    if (!emu.error().empty()) {
      result.passed = false;
      result.message = "drain failed at cycle " + std::to_string(emu.cycle_count()) + ": " + emu.error();
      result.cycle_count = emu.cycle_count();
      return result;
    }
  }

  if (sequence.expect_release_mask &&
      (result.release_mask & *sequence.expect_release_mask) != *sequence.expect_release_mask) {
    std::ostringstream message;
    message << "release mask mismatch at cycle " << emu.cycle_count() << ": expected bits 0x"
            << std::hex << *sequence.expect_release_mask << ", observed 0x" << result.release_mask;
    result.passed = false;
    result.message = message.str();
  }
  result.cycle_count = emu.cycle_count();
  return result;
}

}  // namespace cute::verification
