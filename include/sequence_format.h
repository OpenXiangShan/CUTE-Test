#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "amu_ctrl.h"
#include "optional.h"

namespace cute {
namespace verification {

struct LsuOperation {
  enum class Target { kA, kB, kAcc };
  static constexpr uint8_t kScaleWidth = 4;  // MSew.scale, for either A or B.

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
  // When set, both source types use AmuScaleType (NVFP4, MXFP4, MXINT4,
  // MXFP8 E5M2, MXFP8 E4M3 = 0..4) instead of the unscaled type codes.
  bool block_scaled = false;
};

struct MzeroOperation {
  uint8_t matrix = 0;
};

struct ReleaseOperation {
  uint8_t sync_read = 0;
};

AmuCtrl make_release(uint8_t sync_read);
AmuCtrl make_lsu(const LsuOperation& operation);
AmuCtrl make_mzero(uint8_t matrix);
AmuCtrl make_mma(const MmaOperation& operation);

struct SequenceMemoryInit {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

struct SequenceMemoryExpect {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

enum class SequenceOperationKind {
  kLsu,
  kMma,
  kMzero,
  kRelease,
  kRawAmuCtrl,
};

struct SequenceOperation {
  std::string label;
  SequenceOperationKind kind = SequenceOperationKind::kRawAmuCtrl;
  LsuOperation lsu;
  MmaOperation mma;
  MzeroOperation mzero;
  ReleaseOperation release;
  AmuCtrl raw_command;

  static SequenceOperation from_lsu(std::string label,
                                    const LsuOperation& operation);
  static SequenceOperation from_mma(std::string label,
                                    const MmaOperation& operation);
  static SequenceOperation from_mzero(std::string label, uint8_t matrix);
  static SequenceOperation from_release(std::string label,
                                        uint8_t sync_read);
  static SequenceOperation from_raw(std::string label,
                                    const AmuCtrl& command);

  AmuCtrl encode() const;
};

struct SequenceCompletion {
  uint32_t release_mask = 0;
  uint64_t timeout = 0;
  bool task_idle = true;
};

// Optional external-interface stimulus.  These fields deliberately describe
// only transactions that are derived from a real TileLink A handshake; they
// never let a JSON file invent a source ID or an arbitrary D packet.
struct SequenceAStall {
  uint64_t before_request = 0;
  uint64_t cycles = 0;
};

struct SequenceResponseRule {
  uint64_t request_index = 0;
  uint64_t delay = 0;
};

struct SequenceMatrixResponse {
  uint64_t request_index = 0;
  uint64_t delay = 0;
  std::vector<uint8_t> bytes;
};

struct SequenceResetEvent {
  uint64_t after_a_fire = 0;
  uint64_t cycles = 0;
  bool cancel_outstanding_responses = true;
};

struct SequenceTransport {
  std::vector<SequenceAStall> a_stalls;
  std::vector<SequenceResponseRule> responses;
  std::vector<SequenceMatrixResponse> matrix_responses;
};

struct Sequence {
  std::string name;
  std::vector<SequenceMemoryInit> memory_init;
  std::vector<SequenceMemoryExpect> memory_expect;
  std::vector<SequenceOperation> operations;
  uint64_t command_timeout = 64;
  uint64_t drain_cycles = 0;
  uint64_t memory_response_latency = 0;
  uint64_t memory_response_source_delay = 0;
  SequenceTransport transport;
  std::vector<SequenceResetEvent> reset_events;
  std::vector<std::string> coverage_goals;
  Optional<uint32_t> expect_release_mask;
  Optional<SequenceCompletion> completion;
};

class SequenceParseError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Parses the strict JSON v1 sequence schema described in README.md.
Sequence load_sequence_json(const std::string& path);

// The v1 encoding is shared by all builds. Check the target's smaller
// register file before issuing any commands. An empty string means success.
std::string msync_error(const Sequence& sequence);

}  // namespace verification
}  // namespace cute
