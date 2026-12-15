#pragma once

#include <cstdint>

namespace cute {
namespace verification {

// Host-side copy of NEMU's amu_ctrl_event_t ABI (ame/event.h). Field order is
// part of the AMU control ABI shared with XSAI / SHARE_CTRL.
struct NemuCtrlEvent {
  uint8_t valid = 0;
  uint8_t op = 0;
  uint8_t rm = 0;
  uint8_t md = 0;
  uint8_t sat = 0;
  uint8_t ms1 = 0;
  uint8_t ms2 = 0;
  uint16_t mtilem = 0;
  uint16_t mtilen = 0;
  uint16_t mtilek = 0;
  uint8_t types1 = 0;
  uint8_t types2 = 0;
  uint8_t typed = 0;
  uint8_t isfp = 0;
  uint64_t base = 0;
  uint64_t stride = 0;
  uint64_t pc = 0;
};

}  // namespace verification
}  // namespace cute
