#include "cute_verification/nemu_ctrl_memory.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <sstream>

#include "cute_verification/nemu_ctrl_model.h"

namespace cute {
namespace verification {

bool describe_nemu_matrix_rows(const NemuCtrlEvent& event,
                               std::vector<NemuCtrlMemoryRow>* rows,
                               std::string* error) {
  if (rows == nullptr) {
    if (error != nullptr) *error = "NEMU memory row output is null";
    return false;
  }
  rows->clear();
  if (event.op != 1) return true;
  if (event.typed > 3) {
    if (error != nullptr) {
      *error = "cannot synchronize NEMU mls load with element width " +
               std::to_string(event.typed);
    }
    return false;
  }

  uint64_t row_count = event.mtilem;
  uint64_t columns = event.mtilen;
  // NEMU reports B dimensions in AmuCtrl order. Recover memory-loop order
  // before applying transpose.
  const bool target_b = event.types1 == 0 && event.types2 == 0;
  if (target_b) std::swap(row_count, columns);
  if (event.isfp != 0) std::swap(row_count, columns);

  if (columns > (std::numeric_limits<uint64_t>::max() >> event.typed)) {
    if (error != nullptr) *error = "NEMU mls load row size overflows";
    return false;
  }
  const uint64_t row_size_u64 = columns << event.typed;
  if (row_size_u64 > std::numeric_limits<size_t>::max()) {
    if (error != nullptr) *error = "NEMU mls load row is too large";
    return false;
  }
  const size_t row_size = static_cast<size_t>(row_size_u64);

  rows->reserve(static_cast<size_t>(row_count));
  for (uint64_t row = 0; row < row_count; ++row) {
    if (row != 0 && event.stride >
                        (std::numeric_limits<uint64_t>::max() - event.base) /
                            row) {
      if (error != nullptr) *error = "NEMU mls load row address overflows";
      return false;
    }
    NemuCtrlMemoryRow snapshot;
    snapshot.address = event.base + row * event.stride;
    snapshot.bytes.resize(row_size);
    if (row_size_u64 >
        std::numeric_limits<uint64_t>::max() - snapshot.address) {
      if (error != nullptr) *error = "NEMU mls load range overflows";
      return false;
    }
    rows->push_back(snapshot);
  }
  return true;
}

bool snapshot_nemu_load_memory(NemuCtrlModel& model,
                               const NemuCtrlEvent& event,
                               std::vector<NemuCtrlMemoryRow>* rows,
                               std::string* error) {
  if (event.op != 1 || event.sat != 0) {
    if (rows != nullptr) rows->clear();
    return true;
  }
  if (!describe_nemu_matrix_rows(event, rows, error)) return false;
  for (size_t index = 0; index < rows->size(); ++index) {
    NemuCtrlMemoryRow& row = (*rows)[index];
    if (!model.read_memory(row.address, row.bytes.size(), &row.bytes, error)) {
      return false;
    }
  }
  return true;
}

bool compare_nemu_memory_rows(NemuCtrlModel& model,
                              const std::vector<NemuCtrlMemoryRow>& rows,
                              const MemoryReader& dut_memory,
                              std::string* error) {
  for (size_t row_index = 0; row_index < rows.size(); ++row_index) {
    const NemuCtrlMemoryRow& row = rows[row_index];
    std::vector<uint8_t> expected;
    if (!model.read_memory(row.address, row.bytes.size(), &expected, error)) {
      return false;
    }
    const std::vector<uint8_t> actual =
        dut_memory.read(row.address, row.bytes.size());
    for (size_t byte = 0; byte < expected.size(); ++byte) {
      if (expected[byte] == actual[byte]) continue;
      std::ostringstream message;
      message << "matrix store mismatch at 0x" << std::hex
              << (row.address + byte) << ": NEMU=0x"
              << static_cast<unsigned>(expected[byte]) << " DUT=0x"
              << static_cast<unsigned>(actual[byte]) << std::dec
              << " (row " << row_index << ", byte " << byte << ')';
      if (error != nullptr) *error = message.str();
      return false;
    }
  }
  return true;
}

}  // namespace verification
}  // namespace cute
