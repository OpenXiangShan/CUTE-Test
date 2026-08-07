#pragma once

#include <array>
#include <cstdint>

namespace cute {
namespace verification {

struct AmuCtrl {
  uint8_t op = 0;
  std::array<uint32_t, 5> data{};  // 150-bit Chisel UInt, little-endian words
};

struct MatrixData {
  uint64_t source_id = 0;
  std::array<uint32_t, 16> data{};  // 512-bit MatrixDataBundle.data
  uint8_t channel = 0;
};

}  // namespace verification
}  // namespace cute
