#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "cute_verification/cute_emu.h"
#include "cute_verification/nemu_ctrl_model.h"
#include "cute_verification/nemu_ctrl_runner.h"

namespace cute::verification {

TEST(NemuCtrlRunner, SynchronizesNemuRowsBeforeMatrixLoads) {
  NemuCtrlModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_CTRL_MODEL, &error)) << error;

  NemuCtrlRunConfig config;
  config.image = {0x13, 0x00, 0x00, 0x00};
  CuteEmu emu;
  const NemuCtrlRunResult result = run_nemu_ctrl(emu, model, config);

  ASSERT_TRUE(result.passed) << result.message;
  EXPECT_EQ(result.accepted_operations, 3u);
  EXPECT_EQ(emu.memory().read(0x80001000, 6),
            (std::vector<uint8_t>{0x10, 0x11, 0x12, 0x13, 0x14, 0x15}));
  EXPECT_EQ(emu.memory().read(0x80001010, 6),
            (std::vector<uint8_t>{0x20, 0x21, 0x22, 0x23, 0x24, 0x25}));
  EXPECT_EQ(emu.memory().read(0x80002000, 2),
            (std::vector<uint8_t>{0x30, 0x31}));
  EXPECT_EQ(emu.memory().read(0x80002010, 2),
            (std::vector<uint8_t>{0x40, 0x41}));
  EXPECT_EQ(emu.memory().read(0x80002020, 2),
            (std::vector<uint8_t>{0x50, 0x51}));
  EXPECT_EQ(emu.memory().read(0x80003000, 2),
            (std::vector<uint8_t>{0x60, 0x61}));
  EXPECT_EQ(emu.memory().read(0x80003010, 2),
            (std::vector<uint8_t>{0x70, 0x71}));
  EXPECT_EQ(emu.memory().read(0x80003020, 2),
            (std::vector<uint8_t>{0x80, 0x81}));
}

}  // namespace cute::verification
