#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "sequence_format.h"

namespace cute::verification {

class CuteEmu;

struct SequenceResult {
  bool passed = true;
  std::string message;
  uint64_t cycle_count = 0;
  size_t accepted_operations = 0;
  uint32_t release_mask = 0;
};

class SequenceExecutor {
 public:
  SequenceResult run(CuteEmu& emu, const Sequence& sequence) const;
};

}  // namespace cute::verification
