#include <iostream>
#include <string>

#include "cute_msync.h"
#include "nemu_ctrl_pack.h"
#include "sequence_format.h"

int main() {
  using namespace cute::verification;
  int failures = 0;
  const auto check = [&](bool ok, const char* what) {
    if (!ok) {
      std::cerr << "Failed: " << what << '\n';
      ++failures;
    }
  };
  Sequence sequence;
  sequence.operations.push_back(SequenceOperation::from_release("last", kMsyncRegs - 1));
  SequenceCompletion completion;
  completion.release_mask = 1u << (kMsyncRegs - 1);
  sequence.completion = completion;
  sequence.expect_release_mask = kMsyncMask;
  check(msync_error(sequence).empty(), "highest index and valid masks");
  sequence.operations[0].release.sync_read = kMsyncRegs;
  check(msync_error(sequence).find("sync_read") != std::string::npos, "invalid sync_read");
  if (kMsyncRegs < 32) {
    sequence.operations[0] = SequenceOperation::from_raw("raw", make_release(kMsyncRegs));
    check(msync_error(sequence).find("words[0]") != std::string::npos, "invalid raw release");
    sequence.operations[0] = SequenceOperation::from_release("first", 0);
    sequence.completion->release_mask = kMsyncMask + 1u;
    check(msync_error(sequence).find("completion.release_mask") != std::string::npos,
          "invalid completion mask");
    sequence.completion->release_mask = 1;
    sequence.expect_release_mask = kMsyncMask + 1u;
    check(msync_error(sequence).find("expect_release_mask") != std::string::npos,
          "invalid expected mask");
  }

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
