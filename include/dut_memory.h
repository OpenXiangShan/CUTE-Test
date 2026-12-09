#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "memory_reader.h"

namespace cute::verification {

// Interface between the per-cycle emulator shell (CuteEmu) and the memory
// side of whatever DUT top is built:
//   TestTop        -> MemoryModel (TileLink slave + matrix ingress side door)
//   TestTopWithL2  -> ChiSnModel  (CHI subordinate node, see chi_sn_model.h)
// SequenceExecutor talks to the active implementation through these methods
// only, so JSON cases run unchanged against either top.
class DutMemoryModel : public MemoryReader {
 public:
  ~DutMemoryModel() override = default;

  // Backdoor memory fill (memory_init); read() comes from MemoryReader.
  virtual void load(uint64_t address, const std::vector<uint8_t>& bytes) = 0;

  // Behaviour knobs set from the JSON case. Implementations without the
  // corresponding behaviour accept and ignore them.
  virtual void set_response_latency(uint64_t cycles) = 0;
  virtual void set_response_source_delay(uint64_t cycles) = 0;
  virtual void set_matrix_read_responses(bool enabled) = 0;

  // Per-cycle hooks called by CuteEmu (drive before the negedge eval,
  // observe after it).
  virtual void drive_inputs() = 0;
  virtual void observe_handshakes() = 0;

  // Non-empty after the model detected a protocol violation.
  virtual const std::string& last_error() const = 0;

  // Watchdog detail for failure messages: what the memory side is still
  // holding (transactions, addresses, wait states). Empty by default for
  // models without transaction-level tracking; appended by the runners to
  // completion-timeout diagnostics.
  virtual std::string outstanding_summary() const { return std::string(); }

  // Completion-class event total for the progress watchdog (delivered
  // responses, write beats, matrix data). Monotonically increasing; 0 for
  // models without tracking. Request-side churn must never be counted here
  // (see watchdog.h for the churn/completion distinction).
  virtual uint64_t milestone_stamp() const { return 0; }
};

}  // namespace cute::verification
