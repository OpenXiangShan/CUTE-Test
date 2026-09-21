#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "nemu_ctrl_event.h"
#include "memory_reader.h"

namespace cute {
namespace verification {

class NemuCtrlModel;

struct NemuCtrlMemoryRow {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

// Describe the rows touched by an AME matrix load/store without reading their
// contents. Store rows are intentionally described first and read later: NEMU
// updates its backing memory after the AMU callback returns.
bool describe_nemu_matrix_rows(const NemuCtrlEvent& event,
                               std::vector<NemuCtrlMemoryRow>* rows,
                               std::string* error);

// Snapshot the NEMU memory rows consumed by one matrix load. Stores produce an
// empty snapshot because their destination must come from the DUT.
bool snapshot_nemu_load_memory(NemuCtrlModel& model,
                               const NemuCtrlEvent& event,
                               std::vector<NemuCtrlMemoryRow>* rows,
                               std::string* error);

// Compare the current NEMU bytes in the described rows with the DUT memory
// model. This is used after NEMU has completed the corresponding matrix store.
bool compare_nemu_memory_rows(NemuCtrlModel& model,
                              const std::vector<NemuCtrlMemoryRow>& rows,
                              const MemoryReader& dut_memory,
                              std::string* error);

}  // namespace verification
}  // namespace cute
