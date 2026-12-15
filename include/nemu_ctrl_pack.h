#pragma once

#include <string>

#include "amu_ctrl.h"
#include "nemu_ctrl_event.h"

namespace cute {
namespace verification {

// Pack a SHARE_CTRL AMU control event into the DUT AmuCtrl wire format.
// Returns false and fills *error on unsupported op / invalid fields.
bool pack_nemu_ctrl_event(const NemuCtrlEvent& event, AmuCtrl* out,
                          std::string* error);

}  // namespace verification
}  // namespace cute
