#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "sequence_format.h"

namespace cute {
namespace verification {

enum class GoldenMode { kSemantic, kTestTop, kTestTopWithL2 };

struct GoldenMemoryCallbacks {
  using Read = std::function<bool(uint64_t, uint8_t*, size_t)>;
  using Write = std::function<bool(uint64_t, const uint8_t*, size_t)>;

  Read read;
  Write write;
};

// Loads the modified NEMU provider through its stable C ABI. NEMU currently
// owns global model state, so only one initialized wrapper may be active in a
// process at a time.
class NemuGoldenModel {
 public:
  NemuGoldenModel();
  ~NemuGoldenModel();

  NemuGoldenModel(const NemuGoldenModel&) = delete;
  NemuGoldenModel& operator=(const NemuGoldenModel&) = delete;

  bool open(const std::string& library_path, std::string* error);
  bool initialize(const GoldenMemoryCallbacks& callbacks, std::string* error,
                  GoldenMode mode = GoldenMode::kSemantic);
  bool reset(std::string* error);
  bool execute(const SequenceOperation& operation, size_t operation_index,
               std::string* error);
  void close();

  bool is_open() const;
  bool is_initialized() const;
  bool uses_testtop_geometry() const;

 private:
  class Impl;
  Impl* impl_;
};

}  // namespace verification
}  // namespace cute
