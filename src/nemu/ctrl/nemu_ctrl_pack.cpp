#include "nemu_ctrl_pack.h"

#include "cute_msync.h"
#include "sequence_format.h"

namespace cute {
namespace verification {

bool pack_nemu_ctrl_event(const NemuCtrlEvent& event, AmuCtrl* out,
                          std::string* error) {
  if (out == nullptr) {
    if (error != nullptr) *error = "pack_nemu_ctrl_event: null out";
    return false;
  }
  if (!event.valid) {
    if (error != nullptr) *error = "AMU control event is not valid";
    return false;
  }

  switch (event.op) {
    case 0: {
      MmaOperation operation;
      operation.is_fp = event.isfp != 0;
      operation.saturate = event.sat != 0;
      operation.destination_type = event.typed;
      operation.source_a_type = event.types1;
      operation.source_b_type = event.types2;
      operation.m = event.mtilem;
      operation.n = event.mtilen;
      operation.k = event.mtilek;
      operation.source_a = event.ms1;
      operation.source_b = event.ms2;
      operation.destination = event.md;
      operation.rounding_mode = event.rm;
      *out = make_mma(operation);
      return true;
    }
    case 1: {
      LsuOperation operation;
      operation.store = event.sat != 0;
      operation.transpose = event.isfp != 0;
      if (event.types1 != 0) {
        operation.target = LsuOperation::Target::kAcc;
      } else if (event.types2 != 0) {
        operation.target = LsuOperation::Target::kA;
      } else {
        operation.target = LsuOperation::Target::kB;
      }
      operation.matrix = event.md;
      operation.element_width = event.typed;
      operation.rows = event.mtilem;
      operation.columns = event.mtilen;
      operation.stride = event.stride;
      operation.address = event.base;
      *out = make_lsu(operation);
      return true;
    }
    case 2: {
      if (event.mtilem >= kMsyncRegs) {
        if (error != nullptr) {
          *error = "NEMU mrelease index " + std::to_string(event.mtilem) +
                   " exceeds the msync range 0.." + std::to_string(kMsyncRegs - 1);
        }
        return false;
      }
      *out = make_release(static_cast<uint8_t>(event.mtilem));
      return true;
    }
    case 3: {
      *out = make_mzero(event.md);
      return true;
    }
    default:
      if (error != nullptr) {
        *error = "unsupported AMU control op " + std::to_string(event.op);
      }
      return false;
  }
}

}  // namespace verification
}  // namespace cute
