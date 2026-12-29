#include "sequence_format.h"

#include "cute_msync.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <sstream>
#include <utility>

#include <nlohmann/json.hpp>

namespace cute {
namespace verification {
namespace {

using json = nlohmann::json;

void set_field(AmuCtrl::Data& words, unsigned offset,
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
  if (it == value.end()) {
    schema_error(path, std::string("missing required field '") + key + "'");
  }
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
  return it == object.end()
             ? default_value
             : static_cast<T>(parse_unsigned(*it, path + "." + key, maximum));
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

std::vector<uint8_t> parse_fixed_payload(const json& value,
                                         const std::string& path,
                                         size_t required_size) {
  check_keys(value, path, {"bytes", "pattern", "size"});
  const bool has_bytes = value.contains("bytes");
  const bool has_pattern = value.contains("pattern");
  if (has_bytes == has_pattern) {
    schema_error(path, "must contain exactly one of 'bytes' or 'pattern'");
  }

  std::vector<uint8_t> result;
  if (has_bytes) {
    if (value.contains("size")) {
      schema_error(path + ".size", "is only valid with 'pattern'");
    }
    const json& bytes = value.at("bytes");
    if (!bytes.is_array()) schema_error(path + ".bytes", "must be an array");
    for (size_t index = 0; index < bytes.size(); ++index) {
      result.push_back(static_cast<uint8_t>(parse_unsigned(
          bytes[index], path + ".bytes[" + std::to_string(index) + "]", 255)));
    }
  } else {
    const json& pattern = value.at("pattern");
    if (!pattern.is_array() || pattern.empty()) {
      schema_error(path + ".pattern", "must be a non-empty byte array");
    }
    std::vector<uint8_t> parsed_pattern;
    for (size_t index = 0; index < pattern.size(); ++index) {
      parsed_pattern.push_back(static_cast<uint8_t>(parse_unsigned(
          pattern[index], path + ".pattern[" + std::to_string(index) + "]", 255)));
    }
    const uint64_t size = parse_unsigned(required(value, "size", path),
                                         path + ".size", required_size);
    if (size != required_size) {
      schema_error(path + ".size", "must equal " + std::to_string(required_size));
    }
    result.reserve(required_size);
    for (size_t index = 0; index < required_size; ++index) {
      result.push_back(parsed_pattern[index % parsed_pattern.size()]);
    }
  }
  if (result.size() != required_size) {
    schema_error(path, "must describe exactly " + std::to_string(required_size) + " bytes");
  }
  return result;
}

bool has_request_index(const std::vector<SequenceResponseRule>& entries,
                       uint64_t request_index) {
  return std::any_of(entries.begin(), entries.end(),
                     [request_index](const SequenceResponseRule& entry) {
                       return entry.request_index == request_index;
                     });
}

bool has_request_index(const std::vector<SequenceMatrixResponse>& entries,
                       uint64_t request_index) {
  return std::any_of(entries.begin(), entries.end(),
                     [request_index](const SequenceMatrixResponse& entry) {
                       return entry.request_index == request_index;
                     });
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
  if (operation.element_width == LsuOperation::kScaleWidth &&
      operation.target == LsuOperation::Target::kAcc) {
    schema_error(path + ".target", "scale transfers require 'a' or 'b'");
  }
  return SequenceOperation::from_lsu(optional_label(value, path), operation);
}

SequenceOperation parse_mma(const json& value, const std::string& path) {
  check_keys(value, path,
             {"type", "label", "source_a", "source_b", "destination", "m", "n",
              "k", "source_a_type", "source_b_type", "destination_type", "is_fp",
              "saturate", "rounding_mode", "block_scaled"});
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
  operation.block_scaled = optional_bool(value, "block_scaled", path, false);
  const uint8_t max_source_type = operation.block_scaled ? 4 : 7;
  operation.source_a_type = optional_unsigned<uint8_t>(
      value, "source_a_type", path, 0, max_source_type);
  operation.source_b_type = optional_unsigned<uint8_t>(
      value, "source_b_type", path, 0, max_source_type);
  if (operation.block_scaled &&
      operation.source_a_type != operation.source_b_type) {
    schema_error(path + ".source_b_type",
                 "must match source_a_type for block-scaled MMA");
  }
  operation.destination_type = optional_unsigned<uint8_t>(value, "destination_type", path, 0, 7);
  operation.is_fp = optional_bool(value, "is_fp", path, false);
  operation.saturate = optional_bool(value, "saturate", path, false);
  operation.rounding_mode = optional_unsigned<uint8_t>(value, "rounding_mode", path, 0, 7);
  return SequenceOperation::from_mma(optional_label(value, path), operation);
}

SequenceOperation parse_mzero(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "matrix"});
  const uint8_t matrix = static_cast<uint8_t>(
      parse_unsigned(required(value, "matrix", path), path + ".matrix", 15));
  return SequenceOperation::from_mzero(optional_label(value, path), matrix);
}

SequenceOperation parse_release(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "sync_read"});
  const uint8_t sync_read = static_cast<uint8_t>(
      parse_unsigned(required(value, "sync_read", path), path + ".sync_read", 31));
  return SequenceOperation::from_release(optional_label(value, path), sync_read);
}

SequenceOperation parse_raw_amu_ctrl(const json& value, const std::string& path) {
  check_keys(value, path, {"type", "label", "op", "words"});
  AmuCtrl command;
  command.op = static_cast<uint8_t>(
      parse_unsigned(required(value, "op", path), path + ".op", 3));
  const json& words = required(value, "words", path);
  if (!words.is_array() || words.size() != command.data.size()) {
    schema_error(path + ".words", "must be an array of exactly four 32-bit words");
  }
  for (size_t index = 0; index < command.data.size(); ++index) {
    const uint32_t maximum = index == command.data.size() - 1
                                 ? AmuCtrl::kHighWordMask
                                 : std::numeric_limits<uint32_t>::max();
    command.data[index] = static_cast<uint32_t>(parse_unsigned(
        words[index], path + ".words[" + std::to_string(index) + "]", maximum));
  }
  return SequenceOperation::from_raw(optional_label(value, path), command);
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

}  // namespace

AmuCtrl make_release(uint8_t sync_read) {
  AmuCtrl command;
  command.op = 2;
  // v1 reserves five bits. Valid indices for smaller targets already have
  // zeroes above the low three or four bits consumed by the hardware.
  set_field(command.data, 0, 5, sync_read);
  return command;
}

std::string msync_error(const Sequence& sequence) {
  for (size_t i = 0; i < sequence.operations.size(); ++i) {
    const auto& op = sequence.operations[i];
    const bool raw = op.kind == SequenceOperationKind::kRawAmuCtrl && op.raw_command.op == 2;
    if (!raw && op.kind != SequenceOperationKind::kRelease) continue;
    const unsigned index = raw ? op.raw_command.release_index() : op.release.sync_read;
    if (index >= kMsyncRegs) {
      std::ostringstream message;
      message << "operations[" << i << (raw ? "].words[0] release index " : "].sync_read ")
              << index << " exceeds the msync range 0.." << kMsyncRegs - 1;
      return message.str();
    }
  }
  const auto mask_error = [](const char* field, uint32_t mask) {
    std::ostringstream message;
    message << field << " 0x" << std::hex << mask << " exceeds the msync mask 0x" << kMsyncMask;
    return message.str();
  };
  if (sequence.completion && (sequence.completion->release_mask & ~kMsyncMask)) {
    return mask_error("completion.release_mask", sequence.completion->release_mask);
  }
  if (sequence.expect_release_mask && (*sequence.expect_release_mask & ~kMsyncMask)) {
    return mask_error("expect_release_mask", *sequence.expect_release_mask);
  }
  return {};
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
  set_field(command.data, 53, 1, operation.block_scaled);
  return command;
}

SequenceOperation SequenceOperation::from_lsu(
    std::string label, const LsuOperation& operation) {
  SequenceOperation result;
  result.label = std::move(label);
  result.kind = SequenceOperationKind::kLsu;
  result.lsu = operation;
  return result;
}

SequenceOperation SequenceOperation::from_mma(
    std::string label, const MmaOperation& operation) {
  SequenceOperation result;
  result.label = std::move(label);
  result.kind = SequenceOperationKind::kMma;
  result.mma = operation;
  return result;
}

SequenceOperation SequenceOperation::from_mzero(std::string label,
                                                uint8_t matrix) {
  SequenceOperation result;
  result.label = std::move(label);
  result.kind = SequenceOperationKind::kMzero;
  result.mzero.matrix = matrix;
  return result;
}

SequenceOperation SequenceOperation::from_release(std::string label,
                                                  uint8_t sync_read) {
  SequenceOperation result;
  result.label = std::move(label);
  result.kind = SequenceOperationKind::kRelease;
  result.release.sync_read = sync_read;
  return result;
}

SequenceOperation SequenceOperation::from_raw(std::string label,
                                              const AmuCtrl& command) {
  SequenceOperation result;
  result.label = std::move(label);
  result.kind = SequenceOperationKind::kRawAmuCtrl;
  result.raw_command = command;
  return result;
}

AmuCtrl SequenceOperation::encode() const {
  switch (kind) {
    case SequenceOperationKind::kLsu:
      return make_lsu(lsu);
    case SequenceOperationKind::kMma:
      return make_mma(mma);
    case SequenceOperationKind::kMzero:
      return make_mzero(mzero.matrix);
    case SequenceOperationKind::kRelease:
      return make_release(release.sync_read);
    case SequenceOperationKind::kRawAmuCtrl:
      return raw_command;
  }
  throw std::logic_error("unknown sequence operation kind");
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
             {"version", "name", "description", "memory_init", "command_timeout", "drain_cycles",
              "memory_response_latency", "memory_response_source_delay",
              "memory_expect", "expect_release_mask", "completion", "operations",
              "transport", "events", "coverage_goals"});
  if (parse_unsigned(required(root, "version", file_path), file_path + ".version") != 1) {
    schema_error(file_path + ".version", "must be 1");
  }

  Sequence sequence;
  sequence.name = parse_string(required(root, "name", file_path), file_path + ".name");
  if (sequence.name.empty()) schema_error(file_path + ".name", "must not be empty");
  // Descriptions document stimuli and do not affect execution.
  const auto description = root.find("description");
  if (description != root.end()) {
    (void)parse_string(*description, file_path + ".description");
  }
  sequence.command_timeout = optional_unsigned<uint64_t>(
      root, "command_timeout", file_path, 64, std::numeric_limits<uint64_t>::max());
  const bool has_explicit_drain = root.contains("drain_cycles");
  sequence.drain_cycles = optional_unsigned<uint64_t>(
      root, "drain_cycles", file_path, 0, std::numeric_limits<uint64_t>::max());
  sequence.memory_response_latency = optional_unsigned<uint64_t>(
      root, "memory_response_latency", file_path, 0, 1000000);
  sequence.memory_response_source_delay = optional_unsigned<uint64_t>(
      root, "memory_response_source_delay", file_path, 0, 1000000);
  if (sequence.command_timeout == 0) {
    schema_error(file_path + ".command_timeout", "must be greater than zero");
  }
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
    sequence.drain_cycles = 128;
  }

  if (root.contains("transport")) {
    const json& transport = root.at("transport");
    const std::string path = file_path + ".transport";
    check_keys(transport, path, {"a_stalls", "responses", "matrix_responses"});
    if (transport.contains("a_stalls")) {
      const json& stalls = transport.at("a_stalls");
      if (!stalls.is_array()) schema_error(path + ".a_stalls", "must be an array");
      for (size_t index = 0; index < stalls.size(); ++index) {
        const std::string entry_path = path + ".a_stalls[" + std::to_string(index) + "]";
        const json& entry = stalls[index];
        check_keys(entry, entry_path, {"before_request", "cycles"});
        SequenceAStall parsed;
        parsed.before_request = parse_unsigned(required(entry, "before_request", entry_path),
                                               entry_path + ".before_request");
        parsed.cycles = parse_unsigned(required(entry, "cycles", entry_path),
                                       entry_path + ".cycles");
        if (parsed.cycles == 0) schema_error(entry_path + ".cycles", "must be greater than zero");
        for (const auto& previous : sequence.transport.a_stalls) {
          if (previous.before_request == parsed.before_request) {
            schema_error(entry_path + ".before_request", "must not be duplicated");
          }
        }
        sequence.transport.a_stalls.push_back(parsed);
      }
    }
    if (transport.contains("responses")) {
      const json& responses = transport.at("responses");
      if (!responses.is_array()) schema_error(path + ".responses", "must be an array");
      for (size_t index = 0; index < responses.size(); ++index) {
        const std::string entry_path = path + ".responses[" + std::to_string(index) + "]";
        const json& entry = responses[index];
        check_keys(entry, entry_path, {"request_index", "delay"});
        SequenceResponseRule parsed;
        parsed.request_index = parse_unsigned(required(entry, "request_index", entry_path),
                                              entry_path + ".request_index");
        parsed.delay = parse_unsigned(required(entry, "delay", entry_path),
                                      entry_path + ".delay", 1000000);
        if (has_request_index(sequence.transport.responses, parsed.request_index) ||
            has_request_index(sequence.transport.matrix_responses, parsed.request_index)) {
          schema_error(entry_path + ".request_index", "must not be duplicated");
        }
        sequence.transport.responses.push_back(parsed);
      }
    }
    if (transport.contains("matrix_responses")) {
      const json& responses = transport.at("matrix_responses");
      if (!responses.is_array()) {
        schema_error(path + ".matrix_responses", "must be an array");
      }
      for (size_t index = 0; index < responses.size(); ++index) {
        const std::string entry_path = path + ".matrix_responses[" + std::to_string(index) + "]";
        const json& entry = responses[index];
        check_keys(entry, entry_path, {"request_index", "delay", "data"});
        SequenceMatrixResponse parsed;
        parsed.request_index = parse_unsigned(required(entry, "request_index", entry_path),
                                              entry_path + ".request_index");
        parsed.delay = parse_unsigned(required(entry, "delay", entry_path),
                                      entry_path + ".delay", 1000000);
        parsed.bytes = parse_fixed_payload(required(entry, "data", entry_path),
                                           entry_path + ".data", 64);
        if (has_request_index(sequence.transport.matrix_responses, parsed.request_index) ||
            has_request_index(sequence.transport.responses, parsed.request_index)) {
          schema_error(entry_path + ".request_index",
                       "must not also have a normal response rule");
        }
        sequence.transport.matrix_responses.push_back(std::move(parsed));
      }
    }
  }

  if (root.contains("events")) {
    const json& events = root.at("events");
    const std::string path = file_path + ".events";
    check_keys(events, path, {"reset"});
    if (events.contains("reset")) {
      const json& reset = events.at("reset");
      if (!reset.is_array()) schema_error(path + ".reset", "must be an array");
      for (size_t index = 0; index < reset.size(); ++index) {
        const std::string entry_path = path + ".reset[" + std::to_string(index) + "]";
        const json& entry = reset[index];
        check_keys(entry, entry_path,
                   {"after_a_fire", "cycles", "cancel_outstanding_responses"});
        SequenceResetEvent parsed;
        parsed.after_a_fire = parse_unsigned(required(entry, "after_a_fire", entry_path),
                                             entry_path + ".after_a_fire");
        parsed.cycles = parse_unsigned(required(entry, "cycles", entry_path),
                                       entry_path + ".cycles");
        parsed.cancel_outstanding_responses = optional_bool(
            entry, "cancel_outstanding_responses", entry_path, true);
        if (parsed.after_a_fire == 0) {
          schema_error(entry_path + ".after_a_fire", "must be greater than zero");
        }
        if (parsed.cycles == 0) schema_error(entry_path + ".cycles", "must be greater than zero");
        for (const auto& previous : sequence.reset_events) {
          if (previous.after_a_fire == parsed.after_a_fire) {
            schema_error(entry_path + ".after_a_fire", "must not be duplicated");
          }
        }
        sequence.reset_events.push_back(parsed);
      }
    }
  }

  if (root.contains("coverage_goals")) {
    const json& goals = root.at("coverage_goals");
    if (!goals.is_array()) schema_error(file_path + ".coverage_goals", "must be an array");
    const std::vector<std::string> supported = {
        "a_stalled", "cross_source_reordered", "matrix_response_seen",
        "matrix_response_raced", "runtime_reset_seen",
        "reset_with_outstanding_seen"};
    for (size_t index = 0; index < goals.size(); ++index) {
      const std::string path = file_path + ".coverage_goals[" + std::to_string(index) + "]";
      const std::string goal = parse_string(goals[index], path);
      if (std::find(supported.begin(), supported.end(), goal) == supported.end()) {
        schema_error(path, "is not a supported coverage goal");
      }
      if (std::find(sequence.coverage_goals.begin(), sequence.coverage_goals.end(), goal) !=
          sequence.coverage_goals.end()) {
        schema_error(path, "must not be duplicated");
      }
      sequence.coverage_goals.push_back(goal);
    }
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

  if (root.contains("memory_expect")) {
    const json& memory_expect = root.at("memory_expect");
    if (!memory_expect.is_array()) {
      schema_error(file_path + ".memory_expect", "must be an array");
    }
    for (size_t index = 0; index < memory_expect.size(); ++index) {
      const std::string path =
          file_path + ".memory_expect[" + std::to_string(index) + "]";
      const json& expectation = memory_expect[index];
      check_keys(expectation, path, {"address", "bytes"});
      SequenceMemoryExpect entry;
      entry.address = parse_unsigned(required(expectation, "address", path),
                                     path + ".address");
      const json& bytes = required(expectation, "bytes", path);
      if (!bytes.is_array() || bytes.empty()) {
        schema_error(path + ".bytes", "must be a non-empty byte array");
      }
      for (size_t byte_index = 0; byte_index < bytes.size(); ++byte_index) {
        entry.bytes.push_back(static_cast<uint8_t>(parse_unsigned(
            bytes[byte_index], path + ".bytes[" + std::to_string(byte_index) + "]", 255)));
      }
      sequence.memory_expect.push_back(std::move(entry));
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

}  // namespace verification
}  // namespace cute
