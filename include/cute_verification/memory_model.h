#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "tilelink_memory.h"

class VTestTop;

namespace cute::verification {

class MemoryModel : public MemoryReader {
 public:
  static constexpr size_t kBeatBytes = TileLinkMemory::kBeatBytes;

  explicit MemoryModel(VTestTop* dut);

  void clear();
  void load(uint64_t address, const std::vector<uint8_t>& bytes);
  void store(uint64_t address, const std::vector<uint8_t>& bytes);
  std::vector<uint8_t> read(uint64_t address, size_t size) const override;
  void set_response_latency(uint64_t cycles) { memory_.set_response_latency(cycles); }
  void set_response_source_delay(uint64_t cycles) {
    memory_.set_response_source_delay(cycles);
  }

  void drive_inputs();
  void observe_handshakes();
  const std::string& last_error() const { return memory_.last_error(); }

 private:
  VTestTop* dut_;
  TileLinkMemory memory_;
};

}  // namespace cute::verification
