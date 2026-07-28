#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class VTestTop;

namespace cute::verification {

class MemoryModel {
 public:
  static constexpr size_t kBeatBytes = 32;

  explicit MemoryModel(VTestTop* dut);

  void clear();
  void load(uint64_t address, const std::vector<uint8_t>& bytes);
  void store(uint64_t address, const std::vector<uint8_t>& bytes);
  std::vector<uint8_t> read(uint64_t address, size_t size) const;
  void set_response_latency(uint64_t cycles) { response_latency_ = cycles; }
  void set_response_source_delay(uint64_t cycles) {
    response_source_delay_ = cycles;
  }

  void drive_inputs();
  void observe_handshakes();
  const std::string& last_error() const { return last_error_; }

 private:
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

  uint8_t read_byte(uint64_t address) const;
  void write_byte(uint64_t address, uint8_t value);
  void set_error(std::string message);

  VTestTop* dut_;
  std::unordered_map<uint64_t, uint8_t> memory_;
  std::deque<Response> responses_;
  std::optional<size_t> driven_response_;
  std::optional<WriteTransaction> write_transaction_;
  std::string last_error_;
  uint64_t cycle_ = 0;
  uint64_t response_latency_ = 0;
  uint64_t response_source_delay_ = 0;
};

}  // namespace cute::verification
