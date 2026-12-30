#pragma once

#include <array>
#include <cstdint>

namespace cute {
namespace verification {

constexpr unsigned kMsyncIndexBits = 3;
constexpr unsigned kMsyncCount = 1u << kMsyncIndexBits;
constexpr uint32_t kMsyncMask = (1u << kMsyncCount) - 1;

struct AmuCtrl {
  // AmuCtrlIO.data is a 126-bit UInt, stored least significant word first.
  using Data = std::array<uint32_t, 4>;
  static constexpr uint32_t kHighWordMask = 0x3fffffffu;

  uint8_t op = 0;
  Data data{};
};

struct MatrixData {
  uint64_t source_id = 0;
  std::array<uint32_t, 16> data{};  // 512-bit MatrixDataBundle.data
  uint8_t channel = 0;
};

}  // namespace verification
}  // namespace cute
