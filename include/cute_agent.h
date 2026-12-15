#pragma once

#ifndef CUTE_TEST_WITH_L2
#define CUTE_TEST_WITH_L2 0
#endif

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
#if !CUTE_TEST_WITH_L2
  // The TestTop exposes a matrix-data ingress side door that the TileLink
  // memory model drives; TestTopWithL2 routes matrix data internally, so the
  // matrix part of the agent does not exist in that configuration.
  bool provide_matrix_data(const MatrixData& data);
#endif
  void drive_inputs();
  void observe_handshakes();

  bool amu_ready() const;
#if !CUTE_TEST_WITH_L2
  bool matrix_data_ready() const;
#endif
  bool has_pending_amu_ctrl() const;
#if !CUTE_TEST_WITH_L2
  bool has_pending_matrix_data() const;
#endif
  bool mrelease_valid() const;
  uint32_t mrelease_mask() const;
  bool task_busy() const;
  uint32_t observed_mrelease_mask() const { return observed_mrelease_mask_; }
  uint32_t last_mrelease_mask() const { return last_mrelease_mask_; }

  // Completion-class counters for the progress watchdog (see watchdog.h):
  // accepted amu commands and mrelease pulses.  The pulse count differs from
  // observed_mrelease_mask_: the mask ORs and saturates, so a second pulse
  // on an already-set bit would look like silence.
  uint64_t accepted_ctrl_count() const { return accepted_ctrl_count_; }
  uint64_t mrelease_pulse_count() const { return mrelease_pulse_count_; }

 private:
  CUTE_MODEL_CLASS* dut_;
  bool amu_pending_ = false;
  AmuCtrl amu_command_{};
#if !CUTE_TEST_WITH_L2
  bool matrix_pending_ = false;
  MatrixData matrix_data_{};
#endif
  uint32_t observed_mrelease_mask_ = 0;
  uint32_t last_mrelease_mask_ = 0;
  uint64_t accepted_ctrl_count_ = 0;
  uint64_t mrelease_pulse_count_ = 0;
};

}  // namespace cute::verification
