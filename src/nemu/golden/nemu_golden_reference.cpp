#include "nemu_golden_reference.h"
#include "sequence_releases.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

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

// Half-open byte ranges. Keep logical rows for reporting, but allow the
// provider to split a row or combine adjacent rows in its write callbacks.
using Span = std::pair<uint64_t, uint64_t>;
using Spans = std::vector<Span>;
constexpr uint64_t kAddressLimit = uint64_t{1} << 48;

Spans merged(Spans spans) {
  std::sort(spans.begin(), spans.end());
  Spans result;
  for (const auto& span : spans) {
    if (!result.empty() && span.first <= result.back().second) {
      result.back().second = std::max(result.back().second, span.second);
    } else {
      result.push_back(span);
    }
  }
  return result;
}

bool store_rows(const LsuOperation& operation, bool testtop, Spans* output) {
  const bool scale = operation.element_width == LsuOperation::kScaleWidth;
  const bool acc = operation.target == LsuOperation::Target::kAcc;
  uint64_t rows = operation.rows, columns = operation.columns;
  if (operation.target == LsuOperation::Target::kB && !scale) std::swap(rows, columns);
  if (operation.transpose) std::swap(rows, columns);
  if (!rows || !columns) return true;

  uint64_t bytes;
  if (scale) {
    bytes = columns;
  } else if (operation.element_width == 7) {
    bytes = (columns + 1) / 2;
  } else if (operation.element_width <= 3) {
    bytes = columns << (testtop && acc ? 2 : operation.element_width);
  } else {
    return false;
  }
  for (uint64_t row = 0; row < rows; ++row) {
    const uint64_t address = operation.address + operation.stride * row;
    uint64_t end = address + bytes;
    // ScaleStorerLegacy emits full 64-byte puts. Compact rows share beats.
    if (testtop && scale && !operation.transpose &&
        (operation.stride != bytes || row + 1 == rows)) {
      end = (end + 63) & ~uint64_t{63};
    }
    if (end > kAddressLimit) return false;
    output->emplace_back(address, end);
  }
  return true;
}

}  // namespace

bool generate_nemu_golden_expectations(
    const Sequence& sequence, const std::string& library_path,
    std::vector<SequenceMemoryExpect>* expectations, std::string* error,
    GoldenMode mode) {
  if (expectations == nullptr) {
    if (error != nullptr) *error = "golden expectation output is null";
    return false;
  }
  expectations->clear();
  if (!sequence.reset_events.empty()) {
    if (error) *error = "NEMU Golden cannot predict partial stores across a runtime reset; "
                        "use NEMU=off for the transport and memory_expect checks";
    return false;
  }

  GoldenMemory memory;
  for (const auto& initializer : sequence.memory_init) {
    memory.load(initializer.address, initializer.bytes);
  }

  Spans writes;
  GoldenMemoryCallbacks callbacks;
  callbacks.read = [&memory](uint64_t address, uint8_t* destination,
                              size_t size) {
    if (address >= kAddressLimit || size > kAddressLimit - address) return false;
    return memory.read(address, destination, size);
  };
  callbacks.write = [&memory, &writes](uint64_t address, const uint8_t* source,
                                      size_t size) {
    if (address >= kAddressLimit || size > kAddressLimit - address) return false;
    if (size) writes.emplace_back(address, address + size);
    return memory.write(address, source, size);
  };

  NemuGoldenModel model;
  if (!model.open(library_path, error) ||
      !model.initialize(callbacks, error, mode) || !model.reset(error)) {
    return false;
  }

  Spans stores;
  for (size_t index = 0; index < sequence.operations.size(); ++index) {
    const SequenceOperation& operation = sequence.operations[index];
    writes.clear();
    if (operation.kind == SequenceOperationKind::kRelease && operation.release.sync_read < 32) {
      const auto release = SequenceOperation::from_release(
          operation.label, SequenceReleases::physical_index(operation.release.sync_read));
      if (!model.execute(release, index, error)) return false;
    } else if (!model.execute(operation, index, error)) {
      return false;
    }
    Spans rows;
    if (operation.kind == SequenceOperationKind::kLsu && operation.lsu.store &&
        !store_rows(operation.lsu, model.uses_testtop_geometry(), &rows)) {
      if (error) *error = "Invalid Golden store geometry at operation " + std::to_string(index);
      return false;
    }
    if (merged(writes) != merged(rows)) {
      if (error) *error = "Golden write callback ranges disagree with operation " +
                          std::to_string(index) + " ('" + operation.label + "')";
      return false;
    }
    stores.insert(stores.end(), rows.begin(), rows.end());
  }

  // A later store may overwrite part of an earlier one. Always compare final memory.
  for (const Span& store : stores) {
    SequenceMemoryExpect expectation;
    expectation.address = store.first;
    expectation.bytes = memory.copy(store.first, store.second - store.first);
    expectations->push_back(std::move(expectation));
  }
  return true;
}

}  // namespace verification
}  // namespace cute
