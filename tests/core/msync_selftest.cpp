#include <iostream>
#include <string>

#include "cute_msync.h"
#include "nemu_ctrl_pack.h"
#include "sequence_format.h"
#include "sequence_releases.h"

namespace {
using namespace cute::verification;

template <unsigned Registers>
bool maps_all_releases() {
  ReleaseTracker<Registers> releases;
  for (unsigned i = 0; i < 32; ++i) {
    AmuCtrl command = make_release(i);
    command.data[0] |= 0xabcde000;
    command.data[1] = 0x12345678;
    const auto mapped = releases.map_command(command);
    if (mapped.data[0] != (0xabcde000 | (i % Registers)) ||
        mapped.data[1] != command.data[1] || mapped.op != 2) return false;
    releases.accept(command);
  }
  // Return bits in a different order, keeping FIFO order per physical bit.
  uint32_t expected = 0;
  for (unsigned base = 0; base < 32; base += Registers) {
    for (unsigned bit = Registers; bit-- > 0;) {
      const uint32_t pulse = 1u << bit;
      const uint32_t next = expected | (1u << (base + bit));
      if (releases.logical_mask(pulse) != next || releases.logical_mask() != expected) return false;
      releases.observe(pulse);
      if (releases.logical_mask() != next) return false;
      expected = next;
    }
  }
  return expected == UINT32_MAX;
}
}  // namespace

int main() {
  using namespace cute::verification;
  int failures = 0;
  const auto check = [&](bool ok, const char* what) {
    if (!ok) {
      std::cerr << "Failed: " << what << '\n';
      ++failures;
    }
  };
  check(maps_all_releases<8>(), "8-register mapping");
  check(maps_all_releases<16>(), "16-register mapping");
  check(maps_all_releases<32>(), "32-register identity");

  ReleaseTracker<8> releases;
  auto other = make_release(31);
  other.op = 1;
  check(releases.map_command(other).data == other.data, "non-release payload");
  releases.accept(other);
  releases.accept(make_release(11));
  releases.accept(make_release(19));
  releases.observe(0x8);
  check(releases.logical_mask() == 0x800, "one pulse cannot satisfy aliases");
  releases.cancel_pending();
  releases.accept(make_release(3));
  releases.observe(0x8);
  check(releases.logical_mask() == 0x808, "reset keeps completed releases and drops pending ones");
  releases.observe(0x80);
  check(releases.logical_mask() == 0x808, "unmatched pulse cannot satisfy a logical release");

  NemuCtrlEvent event;
  event.valid = 1;
  event.op = 2;
  event.mtilem = kMsyncRegs - 1;
  AmuCtrl command;
  std::string error;
  check(pack_nemu_ctrl_event(event, &command, &error) && command.data[0] == event.mtilem,
        "NEMU highest index");
  event.mtilem = kMsyncRegs;
  check(!pack_nemu_ctrl_event(event, &command, &error), "NEMU invalid index");
  return failures != 0;
}
