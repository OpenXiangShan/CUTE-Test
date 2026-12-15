#pragma once

#ifndef CUTE_TEST_WITH_L2
#define CUTE_TEST_WITH_L2 0
#endif

#if CUTE_TEST_WITH_L2

#include <cstdint>
#include <string>
#include <vector>

#include "chi_sn_core.h"
#include "dut_memory.h"

class CUTE_MODEL_CLASS;

namespace cute::verification {

class Scoreboard;

// Verilator binding for ChiSnCore on the TestTopWithL2 top: maps the DUT's
// DecoupledPortIO CHI channels (tx_req/tx_rsp/tx_dat out, rx_rsp/rx_dat in,
// rx_snp held silent) onto the pure-logic model. Implements DutMemoryModel so
// CuteEmu / SequenceExecutor drive it exactly like the TileLink MemoryModel.
class ChiSnModel : public DutMemoryModel {
 public:
  explicit ChiSnModel(CUTE_MODEL_CLASS* dut);

  // Boundary scoreboard feed (Verilator twin of the VCS DPI observe_write
  // path): store data can stay dirty in the write-back L2 and never reach
  // the SN memory within the run, so the scoreboard also records writes
  // observed at the CUTE->L2 boundary probe (io.l2Write). CuteEmu wires
  // this to its Scoreboard; null (default) keeps the old behaviour.
  void set_write_observer(Scoreboard* observer);

  void load(uint64_t address, const std::vector<uint8_t>& bytes) override;
  std::vector<uint8_t> read(uint64_t address, size_t size) const override;
  void set_response_latency(uint64_t cycles) override;
  // Per-source delay has no CHI meaning here yet; accepted and ignored.
  void set_response_source_delay(uint64_t cycles) override;
  // The L2 routes matrix data internally; nothing to enable.
  void set_matrix_read_responses(bool enabled) override;

  void drive_inputs() override;
  void observe_handshakes() override;

  const std::string& last_error() const override { return core_.error(); }
  std::string outstanding_summary() const override {
    return core_.outstanding_summary();
  }
  uint64_t milestone_stamp() const override {
    return core_.milestone_stamp();
  }

 private:
  CUTE_MODEL_CLASS* dut_;
  ChiSnCore core_;
  Scoreboard* write_observer_ = nullptr;
};

}  // namespace cute::verification

#endif  // CUTE_TEST_WITH_L2
