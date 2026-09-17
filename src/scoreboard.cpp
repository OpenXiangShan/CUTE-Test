#include "cute_verification/scoreboard.h"

#include <iomanip>
#include <sstream>
#include <utility>

namespace cute {
namespace verification {

void Scoreboard::expect_memory(uint64_t address,
                               std::vector<uint8_t> expected) {
  memory_expectations_.push_back({address, std::move(expected)});
}

void Scoreboard::observe_memory_write(uint64_t address, const uint8_t* data,
                                      const uint8_t* mask, size_t size) {
  for (size_t index = 0; index < size; ++index) {
    if (mask == nullptr || mask[index] != 0) {
      observed_memory_[address + index] = data[index];
    }
  }
}

void Scoreboard::add_checker(Checker checker) {
  checkers_.push_back(std::move(checker));
}

void Scoreboard::add_checker(const ResultChecker& checker) {
  add_checker([&checker](const MemoryReader& memory) {
    return checker.check(memory);
  });
}

ScoreboardReport Scoreboard::check(const MemoryReader& memory) const {
  ScoreboardReport report;
  std::ostringstream errors;
  for (const auto& expectation : memory_expectations_) {
    const auto actual = memory.read(expectation.address, expectation.expected.size());
    std::vector<uint8_t> compared = actual;
    for (size_t index = 0; index < compared.size(); ++index) {
      const auto observed = observed_memory_.find(expectation.address + index);
      if (observed != observed_memory_.end()) compared[index] = observed->second;
    }
    if (compared == expectation.expected) continue;
    report.passed = false;
    errors << "memory mismatch at 0x" << std::hex << expectation.address;
    for (size_t i = 0; i < expectation.expected.size(); ++i) {
      if (compared[i] != expectation.expected[i]) {
        errors << " [byte " << std::dec << i << ": expected 0x"
               << std::hex << static_cast<unsigned>(expectation.expected[i])
               << ", got 0x" << static_cast<unsigned>(compared[i]) << "]";
        break;
      }
    }
    errors << '\n';
  }
  for (const auto& checker : checkers_) {
    const ScoreboardReport result = checker(memory);
    if (!result.passed) {
      report.passed = false;
      if (!result.message.empty()) errors << result.message << '\n';
    }
  }
  report.message = errors.str();
  return report;
}

void Scoreboard::clear() {
  memory_expectations_.clear();
  observed_memory_.clear();
  checkers_.clear();
}

}  // namespace verification
}  // namespace cute
