#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "cute_verification/nemu_ctrl_event.h"

namespace {

using cute::verification::NemuCtrlEvent;

std::unordered_map<uint64_t, uint8_t> memory;
void (*amu_callback)(NemuCtrlEvent) = nullptr;
int status = 0;

void seed(uint64_t address, size_t size, uint8_t first) {
  for (size_t index = 0; index < size; ++index) {
    memory[address + index] = static_cast<uint8_t>(first + index);
  }
}

void emit_load(uint64_t address, uint64_t stride, uint16_t rows,
               uint16_t columns, uint8_t element_width, bool target_a,
               bool transpose = false) {
  NemuCtrlEvent event;
  event.valid = 1;
  event.op = 1;
  event.base = address;
  event.stride = stride;
  event.mtilem = rows;
  event.mtilen = columns;
  event.typed = element_width;
  event.types2 = target_a ? 1 : 0;
  event.isfp = transpose ? 1 : 0;
  amu_callback(event);
}

}  // namespace

extern "C" void ctrl_init() {
  memory.clear();
  amu_callback = nullptr;
  status = 0;
}

extern "C" void ctrl_memcpy_init(uint64_t address, void* buffer, size_t size,
                                  bool direction) {
  auto* bytes = static_cast<uint8_t*>(buffer);
  for (size_t index = 0; index < size; ++index) {
    if (direction) {
      memory[address + index] = bytes[index];
    } else {
      const auto found = memory.find(address + index);
      bytes[index] = found == memory.end() ? 0 : found->second;
    }
  }
}

extern "C" void ctrl_exec() {
  if (status != 0) return;

  seed(0x80001000, 6, 0x10);
  seed(0x80001010, 6, 0x20);
  emit_load(0x80001000, 0x10, 2, 3, 1, true);

  // NEMU reports B dimensions swapped for AmuCtrl. These encode three
  // two-byte memory rows before transpose handling.
  seed(0x80002000, 2, 0x30);
  seed(0x80002010, 2, 0x40);
  seed(0x80002020, 2, 0x50);
  emit_load(0x80002000, 0x10, 2, 3, 0, false);

  seed(0x80003000, 2, 0x60);
  seed(0x80003010, 2, 0x70);
  seed(0x80003020, 2, 0x80);
  emit_load(0x80003000, 0x10, 2, 3, 0, true, true);

  status = 6;
}

extern "C" int ctrl_status() { return status; }

extern "C" void ctrl_register_amu_callback(
    void (*callback)(NemuCtrlEvent)) {
  amu_callback = callback;
}

extern "C" void ctrl_msync_advance(uint8_t) {}
