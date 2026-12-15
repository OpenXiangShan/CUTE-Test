#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "dut_memory.h"
#include "tilelink_memory.h"

class CUTE_MODEL_CLASS;

namespace cute::verification {

class MemoryModel : public DutMemoryModel {
 public:
  static constexpr size_t kBeatBytes = TileLinkMemory::kBeatBytes;

  explicit MemoryModel(CUTE_MODEL_CLASS* dut);

  void clear();
  void load(uint64_t address, const std::vector<uint8_t>& bytes) override;
  void store(uint64_t address, const std::vector<uint8_t>& bytes);
  std::vector<uint8_t> read(uint64_t address, size_t size) const override;
  void set_response_latency(uint64_t cycles) override {
    response_latency_ = cycles;
    memory_.set_response_latency(cycles);
  }
  void set_response_source_delay(uint64_t cycles) override {
    response_source_delay_ = cycles;
    memory_.set_response_source_delay(cycles);
  }
  void set_matrix_read_responses(bool enabled) override {
    matrix_read_responses_ = enabled;
  }

  void drive_inputs() override;
  void observe_handshakes() override;
  const std::string& last_error() const override { return memory_.last_error(); }
  // D-channel deliveries plus matrix-data beats accepted by the DUT.
  uint64_t milestone_stamp() const override;

  uint64_t matrix_fire_count() const { return matrix_fire_count_; }

 private:
  struct MatrixResponse {
    uint64_t ready_cycle = 0;
    uint64_t source = 0;
    uint8_t channel = 0;
    std::array<uint32_t, 16> data{};
  };

  void schedule_matrix_response(const TileLinkA& request);

  CUTE_MODEL_CLASS* dut_;
  TileLinkMemory memory_;
  std::deque<MatrixResponse> matrix_responses_;
  MatrixResponse matrix_response_{};
  bool matrix_active_ = false;
  bool matrix_read_responses_ = false;
  uint64_t cycle_ = 0;
  uint64_t response_latency_ = 0;
  uint64_t response_source_delay_ = 0;
  uint64_t matrix_fire_count_ = 0;
};

}  // namespace cute::verification
