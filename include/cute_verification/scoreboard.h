#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "memory_model.h"

namespace cute::verification {

struct ScoreboardReport {
  bool passed = true;
  std::string message;

  explicit operator bool() const { return passed; }
};

// A reference model can implement this interface without depending on the
// Verilator model. The checker is intentionally evaluated after simulation,
// when the MemoryModel contains all writes made by CUTE.
class ResultChecker {
 public:
  virtual ~ResultChecker() = default;
  virtual ScoreboardReport check(const MemoryModel& memory) const = 0;
};

class Scoreboard {
 public:
  using Checker = std::function<ScoreboardReport(const MemoryModel&)>;

  void expect_memory(uint64_t address, std::vector<uint8_t> expected);
  void add_checker(Checker checker);
  void add_checker(const ResultChecker& checker);

  ScoreboardReport check(const MemoryModel& memory) const;
  void clear();

 private:
  struct MemoryExpectation {
    uint64_t address;
    std::vector<uint8_t> expected;
  };

  std::vector<MemoryExpectation> memory_expectations_;
  std::vector<Checker> checkers_;
};

}  // namespace cute::verification
