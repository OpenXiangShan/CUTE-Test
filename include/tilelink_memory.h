#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "memory_reader.h"

namespace cute {
namespace verification {

struct TileLinkA {
  bool valid = false;
  uint8_t opcode = 0;
  uint8_t param = 0;
  uint8_t size = 0;
  uint8_t source = 0;
  uint64_t ame_index = 0;
  uint8_t matrix = 0;
  uint64_t address = 0;
  uint32_t mask = 0;
  std::array<uint32_t, 8> data{};
  bool corrupt = false;
};

struct TileLinkD {
  bool valid = false;
  uint8_t opcode = 0;
  uint8_t param = 0;
  uint8_t size = 0;
  uint8_t source = 0;
  uint64_t ame_index = 0;
  bool sink = false;
  bool denied = false;
  std::array<uint32_t, 8> data{};
  bool corrupt = false;
};

struct TileLinkResponseOverride {
  bool suppress = false;
  bool has_delay = false;
  uint64_t delay = 0;
};

// Sparse TileLink memory transport. Adapters drive the returned D payload and
// provide each accepted A transfer plus D-ready once per clock cycle.
class TileLinkMemory : public MemoryReader {
 public:
  static constexpr size_t kBeatBytes = 32;

  void clear();
  void load(uint64_t address, const std::vector<uint8_t>& bytes);
  void store(uint64_t address, const std::vector<uint8_t>& bytes);
  std::vector<uint8_t> read(uint64_t address, size_t size) const override;
  void set_response_latency(uint64_t cycles) { response_latency_ = cycles; }
  void set_response_source_delay(uint64_t cycles) {
    response_source_delay_ = cycles;
  }

  // Applies to the next accepted A transaction only.  It is intentionally a
  // request-derived override: callers cannot fabricate a D source or payload.
  void set_next_response_override(const TileLinkResponseOverride& response) {
    next_response_override_ = response;
    has_next_response_override_ = true;
  }
  void clear_responses();
  size_t pending_response_count() const { return responses_.size(); }

  TileLinkD drive_response();
  void observe(const TileLinkA& request, bool d_ready);
  const std::string& last_error() const { return last_error_; }

  // D-channel deliveries (responses the DUT actually took): completion-class
  // events for the progress watchdog. A-channel acceptance is churn and is
  // deliberately not counted (see watchdog.h).
  uint64_t d_fire_count() const { return d_fire_count_; }
  uint64_t milestone_stamp() const { return d_fire_count_; }

 private:
  struct Response {
    uint8_t opcode = 0;
    uint8_t param = 0;
    uint8_t size = 0;
    uint8_t source = 0;
    uint64_t ame_index = 0;
    uint64_t ready_cycle = 0;
    std::array<uint32_t, 8> data{};
  };

  struct WriteTransaction {
    uint8_t opcode = 0;
    uint8_t size = 0;
    uint8_t source = 0;
    uint64_t ame_index = 0;
    uint64_t address = 0;
    size_t beat = 0;
    size_t beats = 0;
  };

  uint8_t read_byte(uint64_t address) const;
  void write_byte(uint64_t address, uint8_t value);
  void set_error(std::string message);

  std::unordered_map<uint64_t, uint8_t> memory_;
  std::deque<Response> responses_;
  size_t driven_response_ = 0;
  bool has_driven_response_ = false;
  WriteTransaction write_transaction_;
  bool write_active_ = false;
  std::string last_error_;
  uint64_t cycle_ = 0;
  uint64_t response_latency_ = 0;
  uint64_t response_source_delay_ = 0;
  uint64_t d_fire_count_ = 0;
  TileLinkResponseOverride next_response_override_{};
  bool has_next_response_override_ = false;
};

}  // namespace verification
}  // namespace cute
