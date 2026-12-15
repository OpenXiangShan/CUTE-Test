#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cute {
namespace verification {

// Minimal post-simulation memory view shared by all simulator adapters.
class MemoryReader {
 public:
  virtual ~MemoryReader() = default;
  virtual std::vector<uint8_t> read(uint64_t address, size_t size) const = 0;
};

}  // namespace verification
}  // namespace cute
