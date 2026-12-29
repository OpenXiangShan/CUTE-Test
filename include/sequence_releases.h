#pragma once

#include <array>
#include <cstdint>
#include <deque>

#include "amu_ctrl.h"
#include "cute_msync.h"

namespace cute {
namespace verification {

// JSON masks name logical v1 registers. Multiple names can use the same
// physical output, so each pulse retires just one accepted release on it.
template <unsigned Registers>
class ReleaseTracker {
 public:
  static_assert(Registers == 8 || Registers == 16 || Registers == 32,
                "unsupported msync register count");

  static unsigned physical_index(unsigned logical) { return logical % Registers; }

  static AmuCtrl map_command(AmuCtrl command) {
    if (command.op == 2) {
      const unsigned physical = physical_index(command.release_index());
      command.data[0] = (command.data[0] & ~0x1fu) | physical;
    }
    return command;
  }

  void accept(const AmuCtrl& original) {
    if (Registers == 32 || original.op != 2) return;
    const unsigned index = original.release_index();
    pending_[physical_index(index)].push_back(index);
  }

  // A runtime reset discards commands still in the DUT. Previously observed
  // releases remain visible to expect_release_mask across the reset.
  void cancel_pending() {
    for (auto& queue : pending_) queue.clear();
  }

  // Verilator can see the next valid output before the next active edge.
  // A preview must never consume a second command on the same physical bit.
  uint32_t logical_mask(uint32_t preview = 0) const {
    if (Registers == 32) return observed_ | preview;
    uint32_t mask = observed_;
    for (unsigned i = 0; i < Registers && preview; ++i, preview >>= 1) {
      if ((preview & 1u) && !pending_[i].empty()) mask |= 1u << pending_[i].front();
    }
    return mask;
  }

  void observe(uint32_t physical) {
    observed_ = logical_mask(physical);
    if (Registers == 32) return;
    for (unsigned i = 0; i < Registers && physical; ++i, physical >>= 1) {
      if ((physical & 1u) && !pending_[i].empty()) pending_[i].pop_front();
    }
  }

 private:
  std::array<std::deque<unsigned>, Registers> pending_;
  uint32_t observed_ = 0;
};

using SequenceReleases = ReleaseTracker<kMsyncRegs>;

}  // namespace verification
}  // namespace cute
