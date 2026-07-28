#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "cute_agent.h"

namespace cute::verification {

class CuteEmu;

struct LsuOperation {
  enum class Target { kA, kB, kAcc };

  bool store = false;
  bool transpose = false;
  Target target = Target::kA;
  uint8_t matrix = 0;
  uint8_t element_width = 0;  // e8 in the AMU encoding.
  uint16_t rows = 128;
  uint16_t columns = 64;
  uint64_t stride = 32;
  uint64_t address = 0;
};

struct MmaOperation {
  bool is_fp = false;
  bool saturate = false;
  uint8_t destination_type = 0;
  uint8_t source_a_type = 0;
  uint8_t source_b_type = 0;
  uint16_t m = 128;
  uint16_t n = 128;
  uint16_t k = 64;
  uint8_t source_a = 0;
  uint8_t source_b = 1;
  uint8_t destination = 2;
  uint8_t rounding_mode = 0;
};

AmuCtrl make_release(uint8_t sync_read);
AmuCtrl make_lsu(const LsuOperation& operation);
AmuCtrl make_mzero(uint8_t matrix);
AmuCtrl make_mma(const MmaOperation& operation);

struct SequenceMemoryInit {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

struct SequenceOperation {
  std::string label;
  AmuCtrl command;
};

struct SequenceCompletion {
  uint32_t release_mask = 0;
  uint64_t timeout = 0;
  bool task_idle = true;
};

struct Sequence {
  std::string name;
  std::vector<SequenceMemoryInit> memory_init;
  std::vector<SequenceOperation> operations;
  uint64_t command_timeout = 64;
  uint64_t drain_cycles = 0;
  uint64_t memory_response_latency = 0;
  uint64_t memory_response_source_delay = 0;
  std::optional<uint32_t> expect_release_mask;
  std::optional<SequenceCompletion> completion;
};

struct SequenceResult {
  bool passed = true;
  std::string message;
  uint64_t cycle_count = 0;
  size_t accepted_operations = 0;
  uint32_t release_mask = 0;
};

class SequenceParseError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Parses the strict JSON v1 sequence schema described in README.md.
Sequence load_sequence_json(const std::string& path);

class SequenceExecutor {
 public:
  SequenceResult run(CuteEmu& emu, const Sequence& sequence) const;
};

}  // namespace cute::verification
