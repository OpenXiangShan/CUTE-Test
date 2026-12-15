#pragma once

#include <cstdint>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "memory_reader.h"

namespace cute {
namespace verification {

struct ScoreboardReport {
  bool passed = true;
  std::string message;

  explicit operator bool() const { return passed; }
};

// A reference model can implement this interface without depending on a
// simulator-specific DUT wrapper. The checker is evaluated after simulation,
// when the memory view contains all writes made by CUTE.
class ResultChecker {
 public:
  virtual ~ResultChecker() = default;
  virtual ScoreboardReport check(const MemoryReader& memory) const = 0;
};

class Scoreboard {
 public:
  using Checker = std::function<ScoreboardReport(const MemoryReader&)>;

  void expect_memory(uint64_t address, std::vector<uint8_t> expected);
  // Record a write observed at a DUT interface. A zero mask bit leaves that
  // byte untouched, allowing partial writes to be represented.
  void observe_memory_write(uint64_t address, const uint8_t* data,
                            const uint8_t* mask, size_t size);
  void add_checker(Checker checker);
  void add_checker(const ResultChecker& checker);

  ScoreboardReport check(const MemoryReader& memory) const;
  void clear();

 private:
  struct MemoryExpectation {
    uint64_t address;
    std::vector<uint8_t> expected;
  };

  std::vector<MemoryExpectation> memory_expectations_;
  std::map<uint64_t, uint8_t> observed_memory_;
  std::vector<Checker> checkers_;
};

}  // namespace verification
}  // namespace cute
