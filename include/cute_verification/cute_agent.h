#pragma once

#include <array>
#include <cstdint>

#include "amu_ctrl.h"

class CUTE_MODEL_CLASS;

namespace cute::verification {

class CuteAgent {
 public:
  explicit CuteAgent(CUTE_MODEL_CLASS* dut);

  void reset_inputs();
  bool send_amu_ctrl(const AmuCtrl& command);
  bool provide_matrix_data(const MatrixData& data);
  void drive_inputs();
  void observe_handshakes();

  bool amu_ready() const;
  bool matrix_data_ready() const;
  bool has_pending_amu_ctrl() const;
  bool has_pending_matrix_data() const;
  bool mrelease_valid() const;
  uint32_t mrelease_mask() const;
  bool task_busy() const;
  uint32_t observed_mrelease_mask() const { return observed_mrelease_mask_; }

 private:
  CUTE_MODEL_CLASS* dut_;
  bool amu_pending_ = false;
  AmuCtrl amu_command_{};
  bool matrix_pending_ = false;
  MatrixData matrix_data_{};
  uint32_t observed_mrelease_mask_ = 0;
};

}  // namespace cute::verification
