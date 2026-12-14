#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "nemu_ctrl_event.h"

namespace cute {
namespace verification {

// Loads a CONFIG_SHARE_CTRL NEMU shared library and exposes the ctrl_* ABI.
class NemuCtrlModel {
 public:
  using AmuCallback = std::function<void(const NemuCtrlEvent&)>;

  static constexpr uint64_t kDefaultLoadAddr = 0x80000000ull;
  static constexpr int kStatusRunning = 0;
  static constexpr int kStatusHaltOk = 6;

  NemuCtrlModel();
  ~NemuCtrlModel();

  NemuCtrlModel(const NemuCtrlModel&) = delete;
  NemuCtrlModel& operator=(const NemuCtrlModel&) = delete;

  bool open(const std::string& library_path, std::string* error);
  bool initialize(std::string* error);
  bool register_amu_callback(AmuCallback callback, std::string* error);
  bool load_image(uint64_t address, const std::vector<uint8_t>& bytes,
                  std::string* error);
  bool read_memory(uint64_t address, size_t size, std::vector<uint8_t>* bytes,
                   std::string* error);
  bool exec(std::string* error);
  int status() const;
  bool msync_advance(uint8_t sync_idx, std::string* error);
  void close();

  bool is_open() const;
  bool is_initialized() const;

 private:
  class Impl;
  Impl* impl_;
};

}  // namespace verification
}  // namespace cute
