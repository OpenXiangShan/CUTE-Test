#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <gtest/gtest.h>

#include "cute_emu.h"
#include "cute_msync.h"
#include "sequence.h"
#include CUTE_MODEL_HEADER

namespace cute::verification {

namespace {

std::filesystem::path sequence_test_data(const char* file_name) {
  return std::filesystem::path(CUTE_TEST_SOURCE_DIR) / "tests" / "data" / file_name;
}

std::filesystem::path sequence_case_directory() {
  return std::filesystem::path(CUTE_TEST_SOURCE_DIR) / "stimuli" / "cases";
}

struct CapturedMatrixRequest {
  uint64_t source = 0;
  uint8_t channel = 0;

  bool operator==(const CapturedMatrixRequest& other) const {
    return source == other.source && channel == other.channel;
  }
};

std::vector<CapturedMatrixRequest> begin_delayed_matrix_load(
    CuteEmu& emu, LsuOperation operation, size_t source_count) {
  emu.memory().set_response_latency(1000000);
  EXPECT_TRUE(emu.agent().send_amu_ctrl(make_lsu(operation)));

  std::vector<CapturedMatrixRequest> sources;
  for (unsigned cycle = 0; cycle < 1024 && sources.size() < source_count;
       ++cycle) {
    emu.cycle();
    if (!emu.dut().slave_port_0_0_a_valid ||
        !emu.dut().slave_port_0_0_a_ready) {
      continue;
    }
    CapturedMatrixRequest request;
    request.source = emu.dut().slave_port_0_0_a_bits_user_AmeIndex;
    request.channel = 7 - (emu.dut().slave_port_0_0_a_bits_source >> 2);
    if (std::find(sources.begin(), sources.end(), request) == sources.end()) {
      sources.push_back(request);
    }
  }
  EXPECT_EQ(sources.size(), source_count);
  emu.run(4);
  return sources;
}

void fire_constant_matrix_response(CuteEmu& emu,
                                   const CapturedMatrixRequest& request,
                                   bool high) {
  MatrixData data;
  data.source_id = request.source;
  data.channel = request.channel;
  data.data.fill(high ? 0xffffffffU : 0U);
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_matrix_data(); }, 64));
  emu.run(3);
}

}  // namespace

// 验证默认复位流程能够稳定完成：复位期间不应产生仿真错误，
// 且默认复位应准确推进 5 个时钟周期。
TEST(CuteWrapper, ResetIsStable) {
  CuteEmu emu;
  emu.reset();
  EXPECT_TRUE(emu.error().empty()) << emu.error();
  EXPECT_EQ(emu.cycle_count(), 5u);
}

// 验证 MemoryModel 以字节为最小寻址单位，连续写入的数据能够从
// 相同地址按原始字节顺序完整读回。
TEST(CuteWrapper, MemoryModelIsByteAddressable) {
  CuteEmu emu;
  emu.memory().load(0x100, {0x11, 0x22, 0x33, 0x44});
  EXPECT_EQ(emu.memory().read(0x100, 4),
            (std::vector<uint8_t>{0x11, 0x22, 0x33, 0x44}));
}

// 验证读取从未写入过的稀疏内存地址时，MemoryModel 会返回全零，
// 从而为 DUT 提供确定性的默认内存内容。
TEST(CuteWrapper, MemoryReadOfUninitializedBytesIsZero) {
  CuteEmu emu;
  EXPECT_EQ(emu.memory().read(0x123456, 6),
            (std::vector<uint8_t>{0, 0, 0, 0, 0, 0}));
}

// 验证 clear() 会清除此前加载的全部内存内容；清除后再次读取原地址
// 应得到与未初始化内存一致的全零结果。
TEST(CuteWrapper, MemoryClearDropsLoadedBytes) {
  CuteEmu emu;
  emu.memory().load(0x100, {1, 2, 3, 4});
  emu.memory().clear();
  EXPECT_EQ(emu.memory().read(0x100, 4),
            (std::vector<uint8_t>{0, 0, 0, 0}));
}

// 验证 load() 支持对已有地址范围进行局部覆盖，同时保持覆盖范围之外
// 的原有字节不变。
TEST(CuteWrapper, MemoryLoadOverwritesExistingBytes) {
  CuteEmu emu;
  emu.memory().load(0x100, {1, 2, 3, 4});
  emu.memory().load(0x102, {9, 8});
  EXPECT_EQ(emu.memory().read(0x100, 4),
            (std::vector<uint8_t>{1, 2, 9, 8}));
}

// 验证 store() 与 load() 具有一致的内存写入语义，写入的数据能够通过
// read() 原样读取。
TEST(CuteWrapper, MemoryStoreIsAliasForLoad) {
  CuteEmu emu;
  emu.memory().store(0x180, {4, 3, 2, 1});
  EXPECT_EQ(emu.memory().read(0x180, 4),
            (std::vector<uint8_t>{4, 3, 2, 1}));
}

// 验证 Scoreboard 能够发现实际内存与期望内存之间的差异，并在失败报告
// 中给出可识别的 memory mismatch 信息。
TEST(CuteWrapper, ScoreboardReportsMismatch) {
  CuteEmu emu;
  emu.memory().load(0x200, {0xaa, 0xbb});
  emu.scoreboard().expect_memory(0x200, {0xaa, 0xcc});
  const auto report = emu.check_results();
  EXPECT_FALSE(report.passed);
  EXPECT_NE(report.message.find("memory mismatch"), std::string::npos);
}

// 验证 Scoreboard::clear() 会移除已登记的期望值和检查器，使后续结果
// 检查恢复为通过状态。
TEST(CuteWrapper, ScoreboardCanBeCleared) {
  CuteEmu emu;
  emu.scoreboard().expect_memory(0x200, {1});
  emu.scoreboard().clear();
  EXPECT_TRUE(emu.check_results().passed);
}

// 验证外部 reference model 检查器返回失败时，Scoreboard 会保留失败状态
// 并把 reference model 提供的诊断信息传播给调用者。
TEST(CuteWrapper, ScoreboardPropagatesReferenceModelFailure) {
  CuteEmu emu;
  emu.scoreboard().add_checker([](const MemoryReader&) {
    return ScoreboardReport{false, "intentional reference mismatch"};
  });
  const auto report = emu.check_results();
  EXPECT_FALSE(report.passed);
  EXPECT_NE(report.message.find("intentional reference mismatch"),
            std::string::npos);
}

// 验证 Scoreboard 会依次执行所有已注册的检查器，而不是在第一个成功的
// 检查器之后提前结束。
TEST(CuteWrapper, ScoreboardRunsMultipleCheckers) {
  CuteEmu emu;
  unsigned calls = 0;
  emu.scoreboard().add_checker([&](const MemoryReader&) {
    ++calls;
    return ScoreboardReport{};
  });
  emu.scoreboard().add_checker([&](const MemoryReader&) {
    ++calls;
    return ScoreboardReport{};
  });
  EXPECT_TRUE(emu.check_results().passed);
  EXPECT_EQ(calls, 2u);
}

// 验证用户可以通过继承 ResultChecker 接入自定义 reference model，且该
// 对象能够读取 MemoryModel 并参与最终结果判定。
TEST(CuteWrapper, ResultCheckerSubclassCanBeRegistered) {
  class ZeroChecker final : public ResultChecker {
   public:
    ScoreboardReport check(const MemoryReader& memory) const override {
      return {memory.read(0x700, 1)[0] == 0, "expected zero"};
    }
  } checker;
  CuteEmu emu;
  emu.scoreboard().add_checker(checker);
  EXPECT_TRUE(emu.check_results().passed);
}

// 验证 TileLink Get 请求会读取指定地址的数据，并生成携带原 source ID
// 和小端序数据的 AccessAckData 响应。
TEST(CuteWrapper, TileLinkGetProducesAccessAckData) {
  CuteEmu emu;
  emu.memory().load(0x400, {0x11, 0x22, 0x33, 0x44});
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 4;  // Get
  dut.slave_port_0_0_a_bits_size = 5;
  dut.slave_port_0_0_a_bits_source = 7;
  dut.slave_port_0_0_a_bits_user_AmeIndex = 0x25;
  dut.slave_port_0_0_a_bits_address = 0x400;
  dut.slave_port_0_0_a_bits_mask = 0xffffffffu;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  emu.memory().drive_inputs();
  EXPECT_EQ(dut.slave_port_0_0_d_valid, 1);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_opcode, 1);  // AccessAckData
  EXPECT_EQ(dut.slave_port_0_0_d_bits_source, 7);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_user_AmeIndex, 0x25);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_data[0], 0x44332211u);
}

TEST(CuteWrapper, TileLinkGetReturnsEveryBeatOfWideTransfer) {
  CuteEmu emu;
  emu.memory().load(0x800, {0x11});
  emu.memory().load(0x820, {0x22});
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 4;
  dut.slave_port_0_0_a_bits_size = 6;  // 64 bytes = two 32-byte beats
  dut.slave_port_0_0_a_bits_source = 3;
  dut.slave_port_0_0_a_bits_user_AmeIndex = 0x37;
  dut.slave_port_0_0_a_bits_address = 0x800;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  dut.slave_port_0_0_a_valid = 0;

  emu.memory().drive_inputs();
  ASSERT_EQ(dut.slave_port_0_0_d_valid, 1);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_data[0], 0x11u);
  dut.slave_port_0_0_d_ready = 1;
  emu.memory().observe_handshakes();

  emu.memory().drive_inputs();
  ASSERT_EQ(dut.slave_port_0_0_d_valid, 1);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_source, 3);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_user_AmeIndex, 0x37);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_data[0], 0x22u);
}

// 验证 TileLink PutFullData 会按照总线小端序更新掩码覆盖的全部字节，
// 并返回 source ID 匹配的 AccessAck。
TEST(CuteWrapper, TileLinkPutFullDataUpdatesAllBytes) {
  CuteEmu emu;
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 0;  // PutFullData
  dut.slave_port_0_0_a_bits_size = 5;    // one 32-byte beat
  dut.slave_port_0_0_a_bits_source = 2;
  dut.slave_port_0_0_a_bits_user_AmeIndex = 0x42;
  dut.slave_port_0_0_a_bits_address = 0x500;
  dut.slave_port_0_0_a_bits_mask = 0xffffffffu;
  for (size_t i = 0; i < 8; ++i) dut.slave_port_0_0_a_bits_data[i] = 0;
  dut.slave_port_0_0_a_bits_data[0] = 0x04030201u;
  dut.slave_port_0_0_a_bits_data[1] = 0x08070605u;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  EXPECT_EQ(emu.memory().read(0x500, 8),
            (std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8}));
  emu.memory().drive_inputs();
  EXPECT_EQ(dut.slave_port_0_0_d_bits_opcode, 0);  // AccessAck
  EXPECT_EQ(dut.slave_port_0_0_d_bits_source, 2);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_user_AmeIndex, 0x42);
}

TEST(CuteWrapper, TileLinkPutAcknowledgesAfterFinalWideTransferBeat) {
  CuteEmu emu;
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 0;
  dut.slave_port_0_0_a_bits_size = 6;
  dut.slave_port_0_0_a_bits_source = 4;
  dut.slave_port_0_0_a_bits_address = 0x900;
  dut.slave_port_0_0_a_bits_mask = 0xffffffffu;
  for (size_t i = 0; i < 8; ++i) dut.slave_port_0_0_a_bits_data[i] = 0;
  dut.slave_port_0_0_a_bits_data[0] = 0x04030201u;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  emu.memory().drive_inputs();
  EXPECT_EQ(dut.slave_port_0_0_d_valid, 0);

  dut.slave_port_0_0_a_bits_data[0] = 0x08070605u;
  emu.memory().observe_handshakes();
  dut.slave_port_0_0_a_valid = 0;
  emu.memory().drive_inputs();
  EXPECT_EQ(dut.slave_port_0_0_d_valid, 1);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_opcode, 0);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_source, 4);
  EXPECT_EQ(emu.memory().read(0x900, 4),
            (std::vector<uint8_t>{1, 2, 3, 4}));
  EXPECT_EQ(emu.memory().read(0x920, 4),
            (std::vector<uint8_t>{5, 6, 7, 8}));
}

// 验证 TileLink PutPartialData 严格遵守字节掩码，只更新 mask 中置位的
// byte lane，未选中的内存字节保持不变。
TEST(CuteWrapper, TileLinkPutPartialDataHonorsMask) {
  CuteEmu emu;
  emu.memory().load(0x600, {0, 0, 0, 0});
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 1;  // PutPartialData
  dut.slave_port_0_0_a_bits_size = 5;    // one 32-byte beat
  dut.slave_port_0_0_a_bits_address = 0x600;
  dut.slave_port_0_0_a_bits_mask = 0x5;
  dut.slave_port_0_0_a_bits_data[0] = 0x44332211u;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  EXPECT_EQ(emu.memory().read(0x600, 4),
            (std::vector<uint8_t>{0x11, 0, 0x33, 0}));
}

// 验证内存模型收到当前 wrapper 不支持的 TileLink opcode 时不会静默
// 忽略，而是记录明确的 unsupported 错误。
TEST(CuteWrapper, TileLinkUnsupportedOpcodeIsReported) {
  CuteEmu emu;
  auto& dut = emu.dut();
  dut.slave_port_0_0_a_valid = 1;
  dut.slave_port_0_0_a_bits_opcode = 6;  // AcquireBlock, not in this model
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  EXPECT_NE(emu.memory().last_error().find("unsupported"), std::string::npos);
}

// 验证 Scoreboard 的 expect_memory() 在实际内存与期望字节完全一致时
// 能够返回通过结果。
TEST(CuteWrapper, ScoreboardCanCheckExpectedMemory) {
  CuteEmu emu;
  emu.memory().load(0x200, {0xaa, 0xbb});
  emu.scoreboard().expect_memory(0x200, {0xaa, 0xbb});
  const auto report = emu.check_results();
  EXPECT_TRUE(report.passed) << report.message;
}

TEST(CuteWrapper, ScoreboardUsesObservedMaskedWrites) {
  class Memory final : public MemoryReader {
   public:
    std::vector<uint8_t> read(uint64_t, size_t size) const override {
      return std::vector<uint8_t>(size, 0);
    }
  } memory;
  Scoreboard scoreboard;
  scoreboard.expect_memory(0x200, {0x11, 0x22, 0x33, 0x44});
  const uint8_t data[] = {0x11, 0xaa, 0x33, 0xbb};
  const uint8_t mask[] = {1, 0, 1, 0};
  scoreboard.observe_memory_write(0x200, data, mask, sizeof(data));
  // Unobserved bytes still come from the backend memory and must mismatch.
  EXPECT_FALSE(scoreboard.check(memory).passed);

  // Fill the two missing bytes without overwriting the observed 0x33.
  const uint8_t tail[] = {0x22, 0xcc, 0x44};
  const uint8_t tail_mask[] = {1, 0, 1};
  scoreboard.observe_memory_write(0x201, tail, tail_mask, sizeof(tail));
  EXPECT_TRUE(scoreboard.check(memory).passed);
}

TEST(CuteWrapper, ScoreboardChecksVcsTileLinkMemoryAdapter) {
  TileLinkMemory memory;
  memory.load(0x240, {0xde, 0xad});
  Scoreboard scoreboard;
  scoreboard.expect_memory(0x240, {0xde, 0xad});

  const auto report = scoreboard.check(memory);
  EXPECT_TRUE(report.passed) << report.message;

  scoreboard.expect_memory(0x242, {0x01});
  const auto mismatch = scoreboard.check(memory);
  EXPECT_FALSE(mismatch.passed);
  EXPECT_NE(mismatch.message.find("memory mismatch"), std::string::npos);
}

TEST(CuteWrapper, TileLinkResponseOverrideDelaysOrSuppressesARealRequest) {
  TileLinkA request;
  request.valid = true;
  request.opcode = 4;
  request.size = 5;
  request.source = 7;
  request.address = 0x300;

  TileLinkMemory delayed;
  delayed.load(request.address, {0x5a});
  TileLinkResponseOverride delay;
  delay.has_delay = true;
  delay.delay = 2;
  delayed.set_next_response_override(delay);
  delayed.observe(request, false);
  EXPECT_FALSE(delayed.drive_response().valid);
  delayed.observe(TileLinkA{}, false);
  EXPECT_FALSE(delayed.drive_response().valid);
  delayed.observe(TileLinkA{}, false);
  const TileLinkD response = delayed.drive_response();
  EXPECT_TRUE(response.valid);
  EXPECT_EQ(response.source, request.source);
  EXPECT_EQ(response.data[0], 0x5au);

  TileLinkMemory suppressed;
  TileLinkResponseOverride suppress;
  suppress.suppress = true;
  suppressed.set_next_response_override(suppress);
  suppressed.observe(request, false);
  EXPECT_EQ(suppressed.pending_response_count(), 0u);
  EXPECT_FALSE(suppressed.drive_response().valid);
}

// 验证可以通过 callback 形式接入 reference model，并由 callback 直接
// 读取仿真内存、返回自定义的结果判定和错误描述。
TEST(CuteWrapper, ScoreboardAcceptsReferenceModelCallback) {
  CuteEmu emu;
  emu.scoreboard().add_checker([](const MemoryReader& memory) {
    const auto result = memory.read(0x300, 1);
    return ScoreboardReport{result[0] == 0,
                            "reference model rejected matrix result"};
  });
  EXPECT_TRUE(emu.check_results().passed);
}

// 验证 AMU 控制命令在 ready 到来之前会保持为 pending，完成 Decoupled
// 握手后才从 agent 队列中移除，整个过程不应产生仿真错误。
TEST(CuteWrapper, ControlCommandIsHeldUntilReady) {
  CuteEmu emu;
  emu.reset();
  AmuCtrl command;
  command.op = 0;
  command.data[0] = 1;
  ASSERT_TRUE(emu.agent().send_amu_ctrl(command));
  EXPECT_TRUE(emu.run_until([&] { return !emu.agent().has_pending_amu_ctrl(); },
                            16));
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 验证当前 TestTop 支持的最小合法 AMU 控制 payload 能够成功入队并在
// 给定超时范围内完成握手。
TEST(CuteWrapper, ValidAmuControlPayloadCanBeQueued) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_valid_amu";
  CuteEmu emu(config);
  emu.reset();
  AmuCtrl command;
  command.op = 0;
  command.data[0] = 1;  // valid minimal command for the current TestTop
  ASSERT_TRUE(emu.agent().send_amu_ctrl(command));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_amu_ctrl(); }, 32));
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

TEST(CuteWrapper, AgentRejectsSecondPendingControlCommand) {
  CuteEmu emu;
  AmuCtrl command;
  ASSERT_TRUE(emu.agent().send_amu_ctrl(command));
  EXPECT_FALSE(emu.agent().send_amu_ctrl(command));
}

// 验证 reset_inputs() 会同时取消尚未握手的控制命令和矩阵数据，确保
// 复位后不会残留旧事务。
TEST(CuteWrapper, ResetInputsCancelsPendingTransactions) {
  CuteEmu emu;
  AmuCtrl command;
  MatrixData matrix;
  ASSERT_TRUE(emu.agent().send_amu_ctrl(command));
  ASSERT_TRUE(emu.agent().provide_matrix_data(matrix));
  emu.agent().reset_inputs();
  EXPECT_FALSE(emu.agent().has_pending_amu_ctrl());
  EXPECT_FALSE(emu.agent().has_pending_matrix_data());
}

// 验证矩阵输入在 DUT 尚未 ready 时会持续保持 valid、source ID 和数据，
// 不会因为单次 drive_inputs() 而丢失。
TEST(CuteWrapper, MatrixDataIsHeldUntilReady) {
  CuteEmu emu;
  MatrixData data;
  data.source_id = 3;
  data.data[0] = 0xdeadbeef;
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  emu.agent().drive_inputs();
  EXPECT_TRUE(emu.agent().has_pending_matrix_data());
  EXPECT_EQ(emu.dut().io_matrix_data_in_valid, 1);
  EXPECT_EQ(emu.dut().io_matrix_data_in_bits_data_data[0], 0xdeadbeefu);
}

// 验证 MatrixData 中的 source ID、channel 和全部数据 word 都能无损映射
// 到 TestTop 对应的 Verilator 输入端口。
TEST(CuteWrapper, MatrixDataPreservesAllWordsAndChannel) {
  CuteEmu emu;
  MatrixData data;
  data.source_id = 0x123456789abcdef0ULL;
  data.channel = 7;
  for (size_t i = 0; i < data.data.size(); ++i) data.data[i] = i * 0x11111111u;
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  emu.agent().drive_inputs();
  EXPECT_EQ(emu.dut().io_matrix_data_in_bits_sourceId,
            0x123456789abcdef0ULL);
  EXPECT_EQ(emu.dut().io_matrix_data_in_bits_channel, 7);
  for (size_t i = 0; i < data.data.size(); ++i) {
    EXPECT_EQ(emu.dut().io_matrix_data_in_bits_data_data[i], data.data[i]);
  }
}

// 验证矩阵响应不仅能映射到输入端口，还能在时钟边沿完成一次真实的
// valid/ready 握手，覆盖 TestTop 的外部响应入口。
TEST(CuteWrapper, MatrixDataResponseCanFire) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_matrix_response";
  CuteEmu emu(config);
  emu.reset();

  // Keep the normal TileLink response pending so this test can return the
  // read through TestTop's dedicated matrix-data response port.
  emu.memory().set_response_latency(1000000);
  LsuOperation load;
  load.target = LsuOperation::Target::kA;
  load.matrix = 0;
  load.rows = 1;
  load.columns = 1;
  load.stride = 64;
  load.address = 0x1800000;
  ASSERT_TRUE(emu.agent().send_amu_ctrl(make_lsu(load)));

  CapturedMatrixRequest request;
  bool saw_request = false;
  for (unsigned cycle = 0; cycle < 128 && !saw_request; ++cycle) {
    emu.cycle();
    if (emu.dut().slave_port_0_0_a_valid &&
        emu.dut().slave_port_0_0_a_ready) {
      request.source = emu.dut().slave_port_0_0_a_bits_user_AmeIndex;
      request.channel =
          7 - (emu.dut().slave_port_0_0_a_bits_source >> 2);
      saw_request = true;
    }
  }
  ASSERT_TRUE(saw_request);
  emu.run(4);

  MatrixData data;
  data.source_id = request.source;
  data.channel = request.channel;
  for (size_t i = 0; i < data.data.size(); ++i) {
    data.data[i] = 0x10000000u + static_cast<uint32_t>(i * 0x01010101u);
  }
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_matrix_data(); }, 64));
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 通过真实命令和 matrix ingress 握手反复注入全零/全一响应，验证连续
// C load 均能完成且不会在相邻 payload 之间残留状态。
TEST(CuteWrapper, CLoaderAcceptsAlternatingMatrixPayloads) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_c_payload_toggle";
  CuteEmu emu(config);
  emu.reset();
  emu.memory().set_response_latency(1000000);
  LsuOperation load;
  load.target = LsuOperation::Target::kAcc;
  load.matrix = 0;
  load.rows = 1;
  load.columns = 1;
  load.stride = 64;
  load.address = 0x1c00000;
  for (unsigned response = 0; response < 20; ++response) {
    const auto sources = begin_delayed_matrix_load(emu, load, 1);
    ASSERT_EQ(sources.size(), 1u);
    fire_constant_matrix_response(emu, sources.front(), (response & 1u) != 0);
  }
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 验证已有矩阵响应等待 DUT 接收时，agent 会拒绝第二份矩阵数据，避免
// 未完成事务被后来的 payload 覆盖。
TEST(CuteWrapper, AgentRejectsSecondPendingMatrixResponse) {
  CuteEmu emu;
  MatrixData data;
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  EXPECT_FALSE(emu.agent().provide_matrix_data(data));
}

// 验证 run_until() 在条件始终不成立时会按指定周期数退出并返回失败，
// 同时时钟计数应准确推进到超时值。
TEST(CuteWrapper, RunUntilTimesOutWithoutProgress) {
  CuteEmu emu;
  EXPECT_FALSE(emu.run_until([] { return false; }, 3));
  EXPECT_EQ(emu.cycle_count(), 3u);
}

// 验证 run_until() 进入时若条件已经满足，应立即成功返回，不额外推进
// 任何仿真周期。
TEST(CuteWrapper, RunUntilDoesNotAdvanceWhenAlreadySatisfied) {
  CuteEmu emu;
  EXPECT_TRUE(emu.run_until([] { return true; }, 10));
  EXPECT_EQ(emu.cycle_count(), 0u);
}

// 验证 run(N) 会严格推进 N 个完整时钟周期，保证 wrapper 的周期计数
// 与测试激励保持一致。
TEST(CuteWrapper, RunAdvancesExactCycleCount) {
  CuteEmu emu;
  emu.run(7);
  EXPECT_EQ(emu.cycle_count(), 7u);
}

// 验证复位操作可以连续调用，并且每次指定的复位周期都会累计到仿真
// 周期计数中，过程中不产生错误。
TEST(CuteWrapper, ResetCanBeRepeated) {
  CuteEmu emu;
  emu.reset(2);
  emu.reset(3);
  EXPECT_EQ(emu.cycle_count(), 5u);
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

TEST(CuteWrapper, MReleaseUsesHighestAvailableBit) {
  CuteEmu emu;
  emu.reset();
  if (kMsyncRegs < 32) {
    EXPECT_FALSE(emu.agent().send_amu_ctrl(make_release(kMsyncRegs)));
  }
  ASSERT_TRUE(emu.agent().send_amu_ctrl(make_release(kMsyncRegs - 1)));
  ASSERT_TRUE(emu.run_until([&] { return emu.agent().mrelease_pulse_count() != 0; }, 64));
  EXPECT_EQ(emu.agent().last_mrelease_mask(), 1u << (kMsyncRegs - 1));
}

TEST(CuteSequence, SemanticEncodersMatchAmuBitLayout) {
  EXPECT_EQ(make_release(9).op, 2);
  EXPECT_EQ(make_release(9).data[0], 9u);

  LsuOperation load_a;
  load_a.address = 0x1000;
  const AmuCtrl lsu = make_lsu(load_a);
  EXPECT_EQ(lsu.op, 1);
  EXPECT_EQ(lsu.data[0], 0x04080200u);
  EXPECT_EQ(lsu.data[2], 0x00020000u);
  EXPECT_EQ(lsu.data[3], 0x00400000u);

  const AmuCtrl zero = make_mzero(3);
  EXPECT_EQ(zero.op, 3);
  EXPECT_EQ(zero.data[0], 0x7b8u);

  const AmuCtrl mma = make_mma(MmaOperation{});
  EXPECT_EQ(mma.op, 0);
  EXPECT_EQ(mma.data[0], 0x04010000u);
  EXPECT_EQ(mma.data[1], 0x00008028u);
}

TEST(CuteSequence, BlockScaledBitIsIndependentOfSourceAndRoundingCodes) {
  MmaOperation mma;
  mma.rounding_mode = 7;
  mma.is_fp = true;
  mma.destination_type = 2;
  for (uint8_t code = 0; code <= 4; ++code) {
    SCOPED_TRACE(static_cast<int>(code));
    mma.source_a_type = mma.source_b_type = code;
    mma.block_scaled = true;
    const auto scaled = make_mma(mma);
    EXPECT_EQ(scaled.data[0] & 0x3ffu, 5u | (code << 4) | (code << 7));
    EXPECT_EQ(scaled.data[1], 0x003c8028u);
    mma.block_scaled = false;
    EXPECT_EQ(make_mma(mma).data[1], 0x001c8028u);
  }
}

TEST(CuteSequence, Mxfp4FieldsMatchAmuBitLayout) {
  const auto path = sequence_test_data("mxfp4_smoke.json");
  const Sequence sequence = load_sequence_json(path.string());
  ASSERT_EQ(sequence.operations.size(), 8u);
  EXPECT_EQ(sequence.operations[0].lsu.element_width, 7);
  EXPECT_EQ(sequence.operations[2].lsu.element_width, 4);
  EXPECT_TRUE(sequence.operations[5].mma.block_scaled);

  const auto expect_encoding = [&](size_t index, uint8_t op,
                                   const AmuCtrl::Data& words) {
    const SequenceOperation& operation = sequence.operations[index];
    SCOPED_TRACE(operation.label);
    const AmuCtrl command = operation.encode();
    EXPECT_EQ(command.op, op);
    EXPECT_EQ(command.data, words);
  };
  expect_encoding(2, 1, {0x00408014, 0, 0x02400000, 0x00400000});
  expect_encoding(3, 1, {0x00410014, 0, 0x02600000, 0x04200000});
  expect_encoding(5, 0, {0x80810095, 0x00200020, 0, 0});
}

TEST(CuteSequence, StrictJsonParserRejectsInvalidAmuFields) {
  const auto expect_error = [](const char* fixture, const char* expected) {
    SCOPED_TRACE(fixture);
    try {
      (void)load_sequence_json(sequence_test_data(fixture).string());
      FAIL() << "invalid AMU fields must be rejected";
    } catch (const SequenceParseError& error) {
      EXPECT_NE(std::string(error.what()).find(expected), std::string::npos)
          << error.what();
    }
  };
  expect_error("sequence_bad_scale_load.json", ".scale_load: is not a supported field");
  expect_error("sequence_bad_lsu_scale_type.json", ".target: scale transfers require");
  expect_error("sequence_bad_mma_scale_type.json", ".source_a_type: is out of range");
  expect_error("sequence_bad_block_scaled.json", ".block_scaled: must be a boolean");
  expect_error("sequence_mixed_scale_types.json", ".source_b_type: must match");
  expect_error("sequence_old_mma.json", ".scale_compute_type: is not a supported field");
  expect_error("sequence_bad_raw_size.json", ".words: must be an array of exactly four");
  expect_error("sequence_bad_raw_high_bits.json", ".words[3]: is out of range");
}

TEST(CuteSequence, StrictJsonParserLoadsRawOperation) {
  const Sequence sequence = load_sequence_json(sequence_test_data("sequence_raw.json").string());
  ASSERT_EQ(sequence.name, "raw-control");
  ASSERT_EQ(sequence.operations.size(), 1u);
  EXPECT_EQ(sequence.command_timeout, 12u);
  EXPECT_EQ(sequence.drain_cycles, 0u);
  EXPECT_EQ(sequence.operations[0].label, "raw-release");
  EXPECT_EQ(sequence.operations[0].kind, SequenceOperationKind::kRawAmuCtrl);
  EXPECT_EQ(sequence.operations[0].encode().op, 2);
  EXPECT_EQ(sequence.operations[0].encode().data[0], 4u);

  const auto toggles = load_sequence_json(
      (sequence_case_directory() / "shared/task_payload_toggle_threshold.json").string());
  EXPECT_EQ(toggles.operations.front().encode().data,
            (AmuCtrl::Data{0xffffffff, 0xffffffff, 0xffffffff, 0x3fffffff}));
}

TEST(CuteSequence, PatternMemoryInitializerExpandsToRequestedSize) {
  const Sequence sequence = load_sequence_json(
      sequence_test_data("sequence_pattern_memory.json").string());
  ASSERT_EQ(sequence.memory_init.size(), 1u);
  EXPECT_EQ(sequence.memory_response_latency, 7u);
  EXPECT_EQ(sequence.memory_response_source_delay, 2u);
  EXPECT_EQ(sequence.drain_cycles, 128u);
  EXPECT_EQ(sequence.memory_init[0].address, 0x800u);
  EXPECT_EQ(sequence.memory_init[0].bytes,
            (std::vector<uint8_t>{1, 2, 3, 1, 2, 3, 1, 2}));
}

TEST(CuteSequence, ExternalTransportAndResetSchemaParsesStrictly) {
  const Sequence sequence = load_sequence_json(
      sequence_test_data("sequence_transport.json").string());
  ASSERT_EQ(sequence.transport.a_stalls.size(), 1u);
  EXPECT_EQ(sequence.transport.a_stalls[0].before_request, 3u);
  EXPECT_EQ(sequence.transport.a_stalls[0].cycles, 2u);
  ASSERT_EQ(sequence.transport.responses.size(), 1u);
  EXPECT_EQ(sequence.transport.responses[0].request_index, 4u);
  EXPECT_EQ(sequence.transport.responses[0].delay, 19u);
  ASSERT_EQ(sequence.transport.matrix_responses.size(), 1u);
  EXPECT_EQ(sequence.transport.matrix_responses[0].request_index, 5u);
  EXPECT_EQ(sequence.transport.matrix_responses[0].delay, 7u);
  EXPECT_EQ(sequence.transport.matrix_responses[0].bytes.size(), 64u);
  EXPECT_EQ(sequence.transport.matrix_responses[0].bytes[0], 1u);
  EXPECT_EQ(sequence.transport.matrix_responses[0].bytes[4], 1u);
  ASSERT_EQ(sequence.reset_events.size(), 1u);
  EXPECT_EQ(sequence.reset_events[0].after_a_fire, 6u);
  EXPECT_EQ(sequence.reset_events[0].cycles, 3u);
  EXPECT_TRUE(sequence.reset_events[0].cancel_outstanding_responses);
  EXPECT_EQ(sequence.coverage_goals.size(), 6u);
}

TEST(CuteSequence, MemoryExpectationParsesExpectedBytes) {
  const Sequence sequence = load_sequence_json(
      sequence_test_data("sequence_memory_expect.json").string());
  ASSERT_EQ(sequence.memory_expect.size(), 1u);
  EXPECT_EQ(sequence.memory_expect[0].address, 0x900u);
  EXPECT_EQ(sequence.memory_expect[0].bytes,
            (std::vector<uint8_t>{0xaa, 0xbb, 0xcc}));
}

TEST(CuteSequence, CanonicalCaseParsesSemanticOperations) {
  const auto case_path =
      sequence_test_data("task_controller_operation_classes.json");
  const Sequence sequence = load_sequence_json(case_path.string());
  ASSERT_EQ(sequence.name, "task-controller-operation-classes");
  ASSERT_EQ(sequence.operations.size(), 8u);
  ASSERT_TRUE(sequence.completion.has_value());
  EXPECT_EQ(sequence.drain_cycles, 0u);
  EXPECT_EQ(sequence.completion->release_mask, 0x200u);
  EXPECT_EQ(sequence.completion->timeout, 20000u);
  EXPECT_TRUE(sequence.completion->task_idle);
  EXPECT_EQ(sequence.operations.front().kind, SequenceOperationKind::kLsu);
  EXPECT_EQ(sequence.operations.front().lsu.address, 0x1000u);
  EXPECT_EQ(sequence.operations.front().encode().op, 1);
  EXPECT_EQ(sequence.operations.back().kind, SequenceOperationKind::kRelease);
  EXPECT_EQ(sequence.operations.back().release.sync_read, 9u);
  EXPECT_EQ(sequence.operations.back().encode().op, 2);
}

TEST(CuteSequence, CompletionFenceStopsBeforeTimeout) {
  Sequence sequence;
  sequence.name = "completion-stops-early";
  sequence.operations.push_back(
      SequenceOperation::from_release("completion-fence", 5));
  sequence.completion = SequenceCompletion{1u << 5, 1000};

  CuteEmu emu;
  const SequenceResult result = SequenceExecutor{}.run(emu, sequence);

  EXPECT_TRUE(result.passed) << result.message;
  EXPECT_EQ(result.accepted_operations, 1u);
  EXPECT_EQ(result.release_mask & (1u << 5), 1u << 5);
  EXPECT_LT(result.cycle_count, sequence.completion->timeout);
}

TEST(CuteSequence, LogicalReleaseMasksSurvivePhysicalAliasing) {
  Sequence sequence;
  sequence.operations.push_back(SequenceOperation::from_raw("first", make_release(31)));
  sequence.operations.push_back(SequenceOperation::from_release("second", 15));
  sequence.operations.push_back(SequenceOperation::from_release("last", 7));
  sequence.completion = SequenceCompletion{1u << 7, 64, false};
  sequence.expect_release_mask = (1u << 31) | (1u << 15) | (1u << 7);
  CuteEmu emu;
  const auto result = SequenceExecutor{}.run(emu, sequence);
  ASSERT_TRUE(result.passed) << result.message;
  EXPECT_EQ(result.accepted_operations, 3u);
  EXPECT_EQ(result.release_mask, (1u << (31 % kMsyncRegs)) | (1u << (15 % kMsyncRegs)) | 0x80u);
  EXPECT_EQ(sequence.operations[0].encode().release_index(), 31u);

  // Keeping the expected high bit but dropping its command must fail, even
  // when another release drives the same physical bit.
  sequence.operations.erase(sequence.operations.begin());
  const auto missing = SequenceExecutor{}.run(emu, sequence);
  EXPECT_FALSE(missing.passed);
  EXPECT_NE(missing.message.find("release mask mismatch"), std::string::npos);

  sequence.completion->release_mask = 1u << 31;
  const auto timeout = SequenceExecutor{}.run(emu, sequence);
  EXPECT_FALSE(timeout.passed);
  EXPECT_NE(timeout.message.find("completion condition for release mask"), std::string::npos);
}

TEST(CuteSequence, AllRegisteredCasesPassStrictParsing) {
  const auto parse_suite = [](const char* suite) {
    SCOPED_TRACE(suite);
    size_t parsed = 0;
    for (const auto& entry : std::filesystem::directory_iterator(
             sequence_case_directory() / suite)) {
      if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
      EXPECT_NO_THROW((void)load_sequence_json(entry.path().string()))
          << entry.path();
      ++parsed;
    }
    return parsed;
  };
  EXPECT_GE(parse_suite("shared"), 6u);
  EXPECT_GT(parse_suite("vcs"), 0u);
  EXPECT_GT(parse_suite("int4"), 0u);
  EXPECT_GT(parse_suite("scale"), 0u);
}

TEST(CuteSequence, StrictJsonParserRejectsUnknownFields) {
  try {
    (void)load_sequence_json(sequence_test_data("sequence_unknown_field.json").string());
    FAIL() << "unknown fields must not be ignored";
  } catch (const SequenceParseError& error) {
    EXPECT_NE(std::string(error.what()).find("sync_reed"), std::string::npos);
  }
}

}  // namespace cute::verification
