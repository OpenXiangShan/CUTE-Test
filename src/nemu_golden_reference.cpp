#include "cute_verification/nemu_golden_reference.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cute_verification/nemu_golden_model.h"

namespace cute {
namespace verification {
namespace {

class GoldenMemory {
 public:
  void load(uint64_t address, const std::vector<uint8_t>& source) {
    for (size_t index = 0; index < source.size(); ++index) {
      bytes_[address + index] = source[index];
    }
  }

  bool read(uint64_t address, uint8_t* destination, size_t size) const {
    for (size_t index = 0; index < size; ++index) {
      const auto found = bytes_.find(address + index);
      destination[index] = found == bytes_.end() ? 0 : found->second;
    }
    return true;
  }

  bool write(uint64_t address, const uint8_t* source, size_t size) {
    for (size_t index = 0; index < size; ++index) {
      bytes_[address + index] = source[index];
    }
    return true;
  }

  std::vector<uint8_t> copy(uint64_t address, size_t size) const {
    std::vector<uint8_t> result(size, 0);
    read(address, result.data(), result.size());
    return result;
  }

 private:
  std::unordered_map<uint64_t, uint8_t> bytes_;
};

struct StoreRegion {
  uint64_t address = 0;
  uint64_t stride = 0;
  uint16_t rows = 0;
  size_t row_size = 0;
};

bool store_region(const LsuOperation& operation, StoreRegion* region,
                  std::string* error) {
  if (operation.element_width > 3) {
    if (error != nullptr) {
      *error = "golden store element width is not supported yet";
    }
    return false;
  }

  uint64_t columns = operation.target == LsuOperation::Target::kB
                         ? operation.rows
                         : operation.columns;
  uint64_t rows = operation.target == LsuOperation::Target::kB
                      ? operation.columns
                      : operation.rows;
  if (operation.transpose) std::swap(rows, columns);
  const uint64_t row_size = columns << operation.element_width;
  if (row_size > std::numeric_limits<size_t>::max()) {
    if (error != nullptr) *error = "golden store row is too large";
    return false;
  }
  region->address = operation.address;
  region->stride = operation.stride;
  region->rows = static_cast<uint16_t>(rows);
  region->row_size = static_cast<size_t>(row_size);
  return true;
}

}  // namespace

bool generate_nemu_golden_expectations(
    const Sequence& sequence, const std::string& library_path,
    std::vector<SequenceMemoryExpect>* expectations, std::string* error) {
  if (expectations == nullptr) {
    if (error != nullptr) *error = "golden expectation output is null";
    return false;
  }
  expectations->clear();

  GoldenMemory memory;
  for (const auto& initializer : sequence.memory_init) {
    memory.load(initializer.address, initializer.bytes);
  }

  GoldenMemoryCallbacks callbacks;
  callbacks.read = [&memory](uint64_t address, uint8_t* destination,
                             size_t size) {
    return memory.read(address, destination, size);
  };
  callbacks.write = [&memory](uint64_t address, const uint8_t* source,
                              size_t size) {
    return memory.write(address, source, size);
  };

  NemuGoldenModel model;
  if (!model.open(library_path, error) ||
      !model.initialize(callbacks, error) || !model.reset(error)) {
    return false;
  }

  std::vector<StoreRegion> stores;
  for (size_t index = 0; index < sequence.operations.size(); ++index) {
    const SequenceOperation& operation = sequence.operations[index];
    if (!model.execute(operation, index, error)) return false;
    if (operation.kind == SequenceOperationKind::kLsu &&
        operation.lsu.store) {
      StoreRegion region;
      if (!store_region(operation.lsu, &region, error)) return false;
      stores.push_back(region);
    }
  }

  for (const StoreRegion& store : stores) {
    for (uint16_t row = 0; row < store.rows; ++row) {
      if (row != 0 &&
          store.stride >
              (std::numeric_limits<uint64_t>::max() - store.address) / row) {
        if (error != nullptr) *error = "golden store address overflow";
        return false;
      }
      SequenceMemoryExpect expectation;
      expectation.address = store.address + row * store.stride;
      expectation.bytes = memory.copy(expectation.address, store.row_size);
      expectations->push_back(std::move(expectation));
    }
  }
  return true;
}

}  // namespace verification
}  // namespace cute
