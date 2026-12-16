#include "cute_agent.h"

#include CUTE_MODEL_HEADER

#include <algorithm>
#include <cstddef>

namespace cute::verification {

// The generated port can be narrower than the shared command payload.
template <std::size_t Words>
static void drive_amu_payload(VlWide<Words>& port, const AmuCtrl& command) {
  static_assert(Words <= AmuCtrl{}.data.size(), "AMU port exceeds the command payload");
  std::copy_n(command.data.begin(), Words, port.data());
}

CuteAgent::CuteAgent(CUTE_MODEL_CLASS* dut) : dut_(dut) { reset_inputs(); }

void CuteAgent::reset_inputs() {
  amu_pending_ = false;
  observed_mrelease_mask_ = 0;
  last_mrelease_mask_ = 0;
  accepted_ctrl_count_ = 0;
  mrelease_pulse_count_ = 0;
  dut_->io_ctrl2top_reset = 0;
  dut_->io_ctrl2top_mrelease_ready = 1;
  dut_->io_ctrl2top_amuCtrl_valid = 0;
  dut_->io_ctrl2top_amuCtrl_bits_op = 0;
  dut_->io_ctrl2top_amuCtrl_bits_data = {};
#if !CUTE_TEST_WITH_L2
  matrix_pending_ = false;
  dut_->io_matrix_data_in_valid = 0;
  dut_->io_matrix_data_in_bits_sourceId = 0;
  dut_->io_matrix_data_in_bits_channel = 0;
  for (size_t i = 0; i < 16; ++i) dut_->io_matrix_data_in_bits_data_data[i] = 0;
#endif
}

bool CuteAgent::send_amu_ctrl(const AmuCtrl& command) {
  if (amu_pending_) return false;
  amu_command_ = command;
  amu_pending_ = true;
  return true;
}

#if !CUTE_TEST_WITH_L2
bool CuteAgent::provide_matrix_data(const MatrixData& data) {
  if (matrix_pending_) return false;
  matrix_data_ = data;
  matrix_pending_ = true;
  return true;
}
#endif

void CuteAgent::drive_inputs() {
  dut_->io_ctrl2top_amuCtrl_valid = amu_pending_ ? 1 : 0;
  if (amu_pending_) {
    dut_->io_ctrl2top_amuCtrl_bits_op = amu_command_.op & 0x3;
    drive_amu_payload(dut_->io_ctrl2top_amuCtrl_bits_data, amu_command_);
  }

#if !CUTE_TEST_WITH_L2
  dut_->io_matrix_data_in_valid = matrix_pending_ ? 1 : 0;
  if (matrix_pending_) {
    dut_->io_matrix_data_in_bits_sourceId = matrix_data_.source_id;
    dut_->io_matrix_data_in_bits_channel = matrix_data_.channel & 0x7;
    for (size_t i = 0; i < matrix_data_.data.size(); ++i) {
      dut_->io_matrix_data_in_bits_data_data[i] = matrix_data_.data[i];
    }
  }
#endif
}

void CuteAgent::observe_handshakes() {
  if (mrelease_valid()) {
    last_mrelease_mask_ = mrelease_mask();
    observed_mrelease_mask_ |= last_mrelease_mask_;
    ++mrelease_pulse_count_;
  }
  if (amu_pending_ && dut_->io_ctrl2top_amuCtrl_valid &&
      dut_->io_ctrl2top_amuCtrl_ready) {
    amu_pending_ = false;
    ++accepted_ctrl_count_;
  }
#if !CUTE_TEST_WITH_L2
  if (matrix_pending_ && dut_->io_matrix_data_in_valid &&
      dut_->io_matrix_data_in_ready) {
    matrix_pending_ = false;
  }
#endif
}

bool CuteAgent::amu_ready() const {
  return dut_->io_ctrl2top_amuCtrl_ready != 0;
}

#if !CUTE_TEST_WITH_L2
bool CuteAgent::matrix_data_ready() const {
  return dut_->io_matrix_data_in_ready != 0;
}
#endif

bool CuteAgent::has_pending_amu_ctrl() const { return amu_pending_; }

#if !CUTE_TEST_WITH_L2
bool CuteAgent::has_pending_matrix_data() const { return matrix_pending_; }
#endif

bool CuteAgent::mrelease_valid() const {
  return dut_->io_ctrl2top_mrelease_valid != 0;
}

bool CuteAgent::task_busy() const {
  return dut_->io_verification_task_busy != 0;
}

uint32_t CuteAgent::mrelease_mask() const {
  uint32_t mask = 0;
  const uint8_t* bits[] = {
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_0,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_1,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_2,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_3,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_4,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_5,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_6,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_7,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_8,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_9,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_10,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_11,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_12,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_13,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_14,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_15,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_16,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_17,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_18,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_19,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_20,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_21,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_22,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_23,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_24,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_25,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_26,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_27,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_28,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_29,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_30,
      &dut_->io_ctrl2top_mrelease_bits_msyncRd_31};
  for (unsigned i = 0; i < 32; ++i) mask |= (*bits[i] ? 1u : 0u) << i;
  return mask;
}

}  // namespace cute::verification
