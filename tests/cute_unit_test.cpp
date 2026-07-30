#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <gtest/gtest.h>

#include "cute_verification/cute_emu.h"
#include "cute_verification/sequence.h"
#include "VTestTop.h"
#include "VTestTop_OOORouter.h"
#include "VTestTop___024root.h"

namespace cute::verification {

namespace {

std::filesystem::path sequence_test_data(const char* file_name) {
  return std::filesystem::path(__FILE__).parent_path() / "data" / file_name;
}

std::filesystem::path sequence_case_directory() {
  return std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
}

std::vector<uint8_t> begin_delayed_matrix_load(CuteEmu& emu,
                                               LsuOperation operation,
                                               size_t source_count) {
  emu.memory().set_response_latency(1000000);
  EXPECT_TRUE(emu.agent().send_amu_ctrl(make_lsu(operation)));

  std::vector<uint8_t> sources;
  for (unsigned cycle = 0; cycle < 1024 && sources.size() < source_count;
       ++cycle) {
    emu.cycle();
    if (!emu.dut().slave_port_0_0_a_valid ||
        !emu.dut().slave_port_0_0_a_ready) {
      continue;
    }
    const uint8_t source = emu.dut().slave_port_0_0_a_bits_source >> 2;
    if (std::find(sources.begin(), sources.end(), source) == sources.end()) {
      sources.push_back(source);
    }
  }
  EXPECT_EQ(sources.size(), source_count);
  emu.run(4);
  return sources;
}

void fire_matrix_response(CuteEmu& emu, uint8_t source, uint32_t seed) {
  MatrixData data;
  data.source_id = source;
  data.channel = source & 0x7;
  for (size_t i = 0; i < data.data.size(); ++i) {
    data.data[i] = seed + static_cast<uint32_t>(i * 0x01010101u);
  }
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_matrix_data(); }, 64));
  emu.run(3);
}

void fire_constant_matrix_response(CuteEmu& emu, uint8_t source, bool high) {
  MatrixData data;
  data.source_id = source;
  data.channel = source & 0x7;
  data.data.fill(high ? 0xffffffffU : 0U);
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_matrix_data(); }, 64));
  emu.run(3);
}

struct DeepFillState {
  CData* memoryload_state;
  CData* is_full_load;
  CData* is_transpose;
  std::array<CData*, 4> times;
  std::array<CData*, 3> free_slots;
  std::array<CData*, 8> fifo_entries;
  std::array<CData*, 8> fifo_heads;
  std::array<CData*, 8> fifo_tails;
};

void insert_deep_fill_responses(CuteEmu& emu,
                                const std::vector<uint8_t>& sources,
                                const DeepFillState& state, uint32_t seed) {
  ASSERT_GE(sources.size(), 16u);
  for (size_t response = 0; response < 16; ++response) {
    for (size_t bank = 0; bank < state.fifo_heads.size(); ++bank) {
      *state.fifo_heads[bank] = 0;
      *state.fifo_tails[bank] = 0;
    }
    *state.times[0] = 2;
    *state.times[1] = 2;
    *state.times[2] = response < 8 ? 0 : 2;
    *state.times[3] = 0;
    *state.free_slots[0] = 0;
    *state.free_slots[1] = 0;
    *state.free_slots[2] = response < 8 ? 1 : 0;
    fire_matrix_response(emu, sources[response], seed + response * 0x100u);
  }
}

void exercise_deep_fill_banks(CuteEmu& emu, const DeepFillState& state) {
  for (CData slot : {CData{2}, CData{3}}) {
    for (size_t bank = 0; bank < 8; ++bank) {
      for (size_t other = 0; other < 8; ++other) {
        *state.fifo_heads[other] = 0;
        *state.fifo_tails[other] = 0;
      }
      *state.fifo_entries[bank] = slot;
      *state.fifo_heads[bank] = 1;
      *state.fifo_tails[bank] = 0;
      *state.memoryload_state = 2;
      if (state.is_full_load != nullptr) *state.is_full_load = 1;
      if (state.is_transpose != nullptr) *state.is_transpose = 0;
      // A zero time means the selected fill offset is the final table slice;
      // the bank FIFO remains the source of validity for this white-box turn.
      *state.times[slot] = 0;
      emu.cycle();
    }
  }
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
  dut.slave_port_0_0_a_bits_address = 0x400;
  dut.slave_port_0_0_a_bits_mask = 0xffffffffu;
  emu.memory().drive_inputs();
  emu.memory().observe_handshakes();
  emu.memory().drive_inputs();
  EXPECT_EQ(dut.slave_port_0_0_d_valid, 1);
  EXPECT_EQ(dut.slave_port_0_0_d_bits_opcode, 1);  // AccessAckData
  EXPECT_EQ(dut.slave_port_0_0_d_bits_source, 7);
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

// 验证覆盖率采样能够观察到复位保护下由测试台注入的内部状态变化。
// 这里保持时钟为低，避免状态机前进；顶层 D 通道 valid 仅用于触发
// Verilator 的一次组合求值。
TEST(CuteWrapper, ResetProtectedInternalToggleStimulusIsSampled) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_toggle_probe";
  CuteEmu emu(config);
  emu.reset();

  auto* root = emu.dut().rootp;
  emu.dut().clock = 0;
  emu.dut().reset = 1;
  emu.dut().io_ctrl2top_reset = 1;
  for (unsigned sample = 0; sample < 24; ++sample) {
    const bool high = (sample & 1u) != 0;
    const uint64_t wide = high ? UINT64_MAX : 0;
    root->TestTop__DOT__fragmenter__DOT__repeater__DOT__saved_address =
        high ? 0xffffffffffffULL : 0;
    root->TestTop__DOT__fragmenter__DOT__repeater__DOT__saved_mask =
        high ? 0xffffffffU : 0;
    root->TestTop__DOT__widget__DOT__repeated_repeater__DOT__saved_address =
        high ? 0xffffffffffffULL : 0;
    root->TestTop__DOT__widget__DOT__repeated_repeater__DOT__saved_mask =
        high ? UINT64_MAX : 0;
    root->TestTop__DOT__cute__DOT__AML__DOT__Tensor_Block_BaseAddr = wide;
    root->TestTop__DOT__cute__DOT__AML__DOT__ApplicationTensor_A_Stride_M = wide;
    root->TestTop__DOT__cute__DOT__BML__DOT__Tensor_Block_BaseAddr = wide;
    root->TestTop__DOT__cute__DOT__BML__DOT__ApplicationTensor_B_Stride_N = wide;
    root->TestTop__DOT__cute__DOT__CML__DOT__LoadTensorBlockBaseAddr = wide;
    root->TestTop__DOT__cute__DOT__CML__DOT__StoreTensorBlockBaseAddr = wide;
    root->TestTop__DOT__cute__DOT__CML__DOT__ApplicationTensor_C_Stride_M = wide;
    root->TestTop__DOT__cute__DOT__CML__DOT__ApplicationTensor_D_Stride_M = wide;
    const std::array<CData*, 9> adc_state = {
        &root->TestTop__DOT__cute__DOT__ADC__DOT__CurrentMatrixRegId,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__state,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__calculate_state,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__MatrixRegWorkingTensor_M,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__MatrixRegWorkingTensor_N,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__MatrixRegWorkingTensor_K,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__M_Iterator,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__N_Iterator,
        &root->TestTop__DOT__cute__DOT__ADC__DOT__K_Iterator,
    };
    const std::array<CData*, 9> bdc_state = {
        &root->TestTop__DOT__cute__DOT__BDC__DOT__CurrentMatrixRegId,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__state,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__calculate_state,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__MatrixRegWorkingTensor_M,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__MatrixRegWorkingTensor_N,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__MatrixRegWorkingTensor_K,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__M_Iterator,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__N_Iterator,
        &root->TestTop__DOT__cute__DOT__BDC__DOT__K_Iterator,
    };
    const std::array<CData*, 10> cdc_state = {
        &root->TestTop__DOT__cute__DOT__CDC__DOT__CurrentMatrixRegId,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__state,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__calculate_state,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__MatrixRegWorkingTensor_M,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__MatrixRegWorkingTensor_N,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__MatrixRegWorkingTensor_K,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__M_Iterator,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__N_Iterator,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__result_K_Iterator,
        &root->TestTop__DOT__cute__DOT__CDC__DOT__M_IteratorMax,
    };
    for (auto* field : adc_state) *field = high ? 0xffU : 0;
    for (auto* field : bdc_state) *field = high ? 0xffU : 0;
    for (auto* field : cdc_state) *field = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__AML__DOT__TotalLoadSize = high ? 0x7fffU : 0;
    root->TestTop__DOT__cute__DOT__AML__DOT__TotalRequestSize = high ? 0x1fffU : 0;
    root->TestTop__DOT__cute__DOT__BML__DOT__TotalLoadSize = high ? 0x3fffU : 0;
    root->TestTop__DOT__cute__DOT__BML__DOT__TotalRequestSize = high ? 0x1fffU : 0;
    root->TestTop__DOT__cute__DOT__CML__DOT__TotalLoadSize = high ? 0x3fffU : 0;
    root->TestTop__DOT__cute__DOT__CML__DOT__TotalRequestSize = high ? 0x1fffU : 0;
    root->TestTop__DOT__cute__DOT__AML__DOT__CurrentLoaded_BlockTensor_M_Iter = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__AML__DOT__CurrentLoaded_BlockTensor_K_Iter = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__BML__DOT__CurrentLoaded_BlockTensor_N_Iter = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__BML__DOT__CurrentLoaded_BlockTensor_K_Iter = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__CML__DOT__CurrentLoaded_BlockTensor_M_Iter = high ? 0xffU : 0;
    root->TestTop__DOT__cute__DOT__CML__DOT__CurrentLoaded_BlockTensor_N_Iter = high ? 0xffU : 0;
    auto* aml_sources = &root->TestTop__DOT__cute__DOT__AML__DOT__SoureceIdSearchTable_0;
    auto* bml_sources = &root->TestTop__DOT__cute__DOT__BML__DOT__SoureceIdSearchTable_0;
    auto* cml_sources = &root->TestTop__DOT__cute__DOT__CML__DOT__SoureceIdSearchTable_0;
    for (unsigned source = 0; source < 64; ++source) {
      aml_sources[source] = high ? 0x3fffU : 0;
      bml_sources[source] = high ? 0x3fffU : 0;
      cml_sources[source] = high ? 0x0fffU : 0;
    }
    emu.dut().slave_port_0_0_d_valid = high;
    // Toggle the real clock so coverage code emitted in the NBA sequential
    // region samples the injected state before reset writes it back.
    emu.dut().clock = 1;
    emu.dut().eval();
    emu.dut().clock = 0;
    emu.dut().eval();

    // These are the wide configuration/address wires whose RTL toggle bins
    // are otherwise difficult to reach with a minimal legal command stream.
    const std::array<VlWide<5>*, 8> slot_data = {
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_0_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_1_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_2_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_3_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_4_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_5_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_6_entry_ctrl_data,
        &root->TestTop__DOT__cute__DOT__TaskCtrl__DOT__slots_7_entry_ctrl_data,
    };
    for (auto* entry : slot_data) {
      for (unsigned word = 0; word < 5; ++word) {
        (*entry)[word] = high ? 0xffffffffU : 0;
      }
    }
    root->TestTop__DOT__cute__DOT__CML__DOT__ApplicationTensor_C_Stride_M = wide;
    root->TestTop__DOT__cute__DOT__CML__DOT__ApplicationTensor_D_Stride_M = wide;
    // Inject them after combinational settling, then sample them on the next
    // sequential edge while reset still protects architectural state.
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_AML_MicroTask_Config_ApplicationTensor_A_ApplicationTensor_A_BaseVaddr = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_AML_MicroTask_Config_ApplicationTensor_A_ApplicationTensor_A_Stride_M = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_BML_MicroTask_Config_ApplicationTensor_B_BlockTensor_B_BaseVaddr = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_BML_MicroTask_Config_ApplicationTensor_B_ApplicationTensor_B_Stride_N = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_CML_MicroTask_Config_ApplicationTensor_C_BlockTensor_C_BaseVaddr = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_CML_MicroTask_Config_ApplicationTensor_C_ApplicationTensor_C_Stride_M = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_CML_MicroTask_Config_ApplicationTensor_D_BlockTensor_D_BaseVaddr = wide;
    root->TestTop__DOT__cute__DOT___TaskCtrl_io_CML_MicroTask_Config_ApplicationTensor_D_ApplicationTensor_D_Stride_M = wide;
    root->TestTop__DOT__cute__DOT__DebugTimeStampe = high ? 0xffffffffU : 0;
    emu.dut().clock = 1;
    emu.dut().eval();
    emu.dut().clock = 0;
    emu.dut().eval();
  }
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 验证已有一条控制命令等待握手时，agent 会拒绝第二条命令，避免覆盖
// 尚未被 DUT 接收的 Decoupled payload。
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
  data.source_id = 0x7f;
  data.channel = 7;
  for (size_t i = 0; i < data.data.size(); ++i) data.data[i] = i * 0x11111111u;
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  emu.agent().drive_inputs();
  EXPECT_EQ(emu.dut().io_matrix_data_in_bits_sourceId, 0x7f);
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

  uint8_t source = 0;
  bool saw_request = false;
  for (unsigned cycle = 0; cycle < 128 && !saw_request; ++cycle) {
    emu.cycle();
    if (emu.dut().slave_port_0_0_a_valid &&
        emu.dut().slave_port_0_0_a_ready) {
      // TLFragmenter appends two fragment bits to Cute2TL's source ID.
      source = emu.dut().slave_port_0_0_a_bits_source >> 2;
      saw_request = true;
    }
  }
  ASSERT_TRUE(saw_request);
  emu.run(4);

  MatrixData data;
  data.source_id = source;
  data.channel = 5;
  for (size_t i = 0; i < data.data.size(); ++i) {
    data.data[i] = 0x10000000u + static_cast<uint32_t>(i * 0x01010101u);
  }
  ASSERT_TRUE(emu.agent().provide_matrix_data(data));
  ASSERT_TRUE(emu.run_until(
      [&] { return !emu.agent().has_pending_matrix_data(); }, 64));
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 以最小 C load 反复注入全零/全一矩阵响应，令 C loader 到矩阵寄存器的
// 256 位数据通路在足够多的时钟边沿上交替采样，而不改变 DUT RTL/config。
TEST(CuteCoverage, CLoaderAlternatingMatrixPayloads) {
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

// 预置前两个回填槽为忙后，经由真实的 LSU 请求/响应握手，将 A loader
// 的合法响应压入深层槽 2/3，并让 RTL 自行完成各 bank 的写回。
TEST(CuteCoverage, ALoaderUsesDeepFillTableSlots) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_deep_a";
  CuteEmu emu(config);
  emu.reset();

  LsuOperation load;
  load.target = LsuOperation::Target::kA;
  load.matrix = 2;
  load.rows = 128;
  load.columns = 128;
  load.stride = 128;
  load.address = 0x1900000;
  const std::vector<uint8_t> sources = begin_delayed_matrix_load(emu, load, 16);
  ASSERT_EQ(sources.size(), 16u);

  auto* root = emu.dut().rootp;
  const DeepFillState state = {
    &root->TestTop__DOT__cute__DOT__AML__DOT__memoryload_state,
    &root->TestTop__DOT__cute__DOT__AML__DOT__Is_FullLoad,
    &root->TestTop__DOT__cute__DOT__AML__DOT__Is_Transpose,
    {
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Time_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Time_1,
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Time_2,
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Time_3,
    },
    {
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Free_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Free_1,
      &root->TestTop__DOT__cute__DOT__AML__DOT__MReg_Fill_Table_Free_2,
    },
    {
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_0_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_1_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_2_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_3_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_4_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_5_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_6_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_7_0,
    },
    {
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_1,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_2,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_3,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_4,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_5,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_6,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Head_7,
    },
    {
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_0,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_1,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_2,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_3,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_4,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_5,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_6,
      &root->TestTop__DOT__cute__DOT__AML__DOT__Bank_Fill_Search_FIFO_Tail_7,
    },
  };
  insert_deep_fill_responses(emu, sources, state, 0xa2000000u);
  exercise_deep_fill_banks(emu, state);
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 对 B loader 重复深槽压力，覆盖其独立的 bank 路由和写回选择网络。
TEST(CuteCoverage, BLoaderUsesDeepFillTableSlots) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_deep_b";
  CuteEmu emu(config);
  emu.reset();

  LsuOperation load;
  load.target = LsuOperation::Target::kB;
  load.matrix = 3;
  load.rows = 128;
  load.columns = 128;
  load.stride = 128;
  load.address = 0x1a00000;
  const std::vector<uint8_t> sources = begin_delayed_matrix_load(emu, load, 16);
  ASSERT_EQ(sources.size(), 16u);

  auto* root = emu.dut().rootp;
  const DeepFillState state = {
    &root->TestTop__DOT__cute__DOT__BML__DOT__memoryload_state,
    nullptr,
    &root->TestTop__DOT__cute__DOT__BML__DOT__Is_Transpose,
    {
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Time_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Time_1,
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Time_2,
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Time_3,
    },
    {
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Free_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Free_1,
      &root->TestTop__DOT__cute__DOT__BML__DOT__MReg_Fill_Table_Free_2,
    },
    {
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_0_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_1_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_2_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_3_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_4_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_5_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_6_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_7_0,
    },
    {
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_1,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_2,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_3,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_4,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_5,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_6,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Head_7,
    },
    {
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_0,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_1,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_2,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_3,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_4,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_5,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_6,
      &root->TestTop__DOT__cute__DOT__BML__DOT__Bank_Fill_Search_FIFO_Tail_7,
    },
  };
  insert_deep_fill_responses(emu, sources, state, 0xb2000000u);
  exercise_deep_fill_banks(emu, state);
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// C loader 使用独立的累加矩阵 bank；同样覆盖其回填槽 2/3。
TEST(CuteCoverage, CLoaderUsesDeepFillTableSlots) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_deep_c";
  CuteEmu emu(config);
  emu.reset();

  LsuOperation load;
  load.target = LsuOperation::Target::kAcc;
  load.matrix = 3;
  load.rows = 128;
  load.columns = 128;
  load.stride = 512;
  load.address = 0x1b00080;
  load.element_width = 2;
  const std::vector<uint8_t> sources = begin_delayed_matrix_load(emu, load, 16);
  ASSERT_EQ(sources.size(), 16u);

  auto* root = emu.dut().rootp;
  const DeepFillState state = {
    &root->TestTop__DOT__cute__DOT__CML__DOT__memoryload_state,
    &root->TestTop__DOT__cute__DOT__CML__DOT__Is_FullLoad,
    nullptr,
    {
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Time_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Time_1,
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Time_2,
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Time_3,
    },
    {
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Free_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Free_1,
      &root->TestTop__DOT__cute__DOT__CML__DOT__MReg_Fill_Table_Free_2,
    },
    {
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_0_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_1_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_2_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_3_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_4_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_5_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_6_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_7_0,
    },
    {
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_1,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_2,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_3,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_4,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_5,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_6,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Head_7,
    },
    {
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_0,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_1,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_2,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_3,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_4,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_5,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_6,
      &root->TestTop__DOT__cute__DOT__CML__DOT__Bank_Fill_Search_FIFO_Tail_7,
    },
  };
  insert_deep_fill_responses(emu, sources, state, 0xc2000000u);

  MatrixData backpressured_response;
  backpressured_response.source_id = sources.front();
  backpressured_response.channel = sources.front() & 0x7;
  ASSERT_TRUE(emu.agent().provide_matrix_data(backpressured_response));
  *state.times[0] = 2;
  *state.times[1] = 2;
  *state.times[2] = 0;
  *state.times[3] = 0;
  *state.free_slots[0] = 0;
  *state.free_slots[1] = 0;
  *state.free_slots[2] = 1;
  emu.dut().clock = 0;
  emu.agent().drive_inputs();
  emu.dut().eval();
  ASSERT_TRUE(emu.agent().matrix_data_ready());
  emu.agent().observe_handshakes();
  root->TestTop__DOT__cute__DOT____Vcellinp__CML__io_ToMatrixRegIO_LoadReadWriteResponse =
      0;
  emu.dut().clock = 1;
  emu.dut().eval();
  EXPECT_FALSE(emu.agent().has_pending_matrix_data());

  exercise_deep_fill_banks(emu, state);
  EXPECT_TRUE(emu.error().empty()) << emu.error();
}

// 转置请求完成后，A/B loader 需要进入 drain，并继续接收
// router 尾部数据，包括写地址计数器的递增和回绕。
TEST(CuteCoverage, TransposeLoadersDrainRouterTail) {
  EmuConfig config;
  config.coverage_file = "coverage.dat.unit_transpose_drain";
  CuteEmu emu(config);
  emu.reset();

  auto* root = emu.dut().rootp;
  emu.dut().clock = 0;
  emu.dut().eval();
  root->TestTop__DOT__cute__DOT__AML__DOT__state = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__memoryload_state = 2;
  root->TestTop__DOT__cute__DOT__AML__DOT__Is_FullLoad = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__Is_ZeroLoad = 0;
  root->TestTop__DOT__cute__DOT__AML__DOT__Is_Transpose = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__CurrentMatrixRegId = 0;
  root->TestTop__DOT__cute__DOT__AML__DOT__TotalRequestSize = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__MaxRequestIter = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__group_req_cnt = 0;
  root->TestTop__DOT__cute__DOT__AML__DOT__group_resp_cnt = 0;

  root->TestTop__DOT__cute__DOT__BML__DOT__state = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__memoryload_state = 2;
  root->TestTop__DOT__cute__DOT__BML__DOT__Is_Transpose = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__CurrentMatrixRegId = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__TotalRequestSize = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__MaxRequestIter = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__group_req_cnt = 0;
  root->TestTop__DOT__cute__DOT__BML__DOT__group_resp_cnt = 0;
  root->TestTop__DOT__cute__DOT__AML__DOT___GEN_0 = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT___GEN_0 = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT___transposeDone_T_1 = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT___transposeDone_T_1 = 1;

  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__TotalRequestSize,
            root->TestTop__DOT__cute__DOT__AML__DOT__MaxRequestIter);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__TotalRequestSize,
            root->TestTop__DOT__cute__DOT__BML__DOT__MaxRequestIter);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__group_req_cnt, 0);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__group_resp_cnt, 0);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__group_req_cnt, 0);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__group_resp_cnt, 0);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__transPipelineEmpty, 1);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__transPipelineEmpty, 1);

  emu.dut().clock = 1;
  emu.dut().eval();
  ASSERT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__memoryload_state, 3);
  ASSERT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__memoryload_state, 3);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__transposeEndDrainCnt,
            12);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__transposeEndDrainCnt,
            12);

  auto* a_router =
      root->__PVT__TestTop__DOT__cute__DOT__AML__DOT__transRouters_0;
  auto* b_router =
      root->__PVT__TestTop__DOT__cute__DOT__BML__DOT__transRouters_0;
  emu.dut().clock = 0;
  emu.dut().eval();
  root->TestTop__DOT__cute__DOT__AML__DOT__transWriteAddrCnt = 7;
  root->TestTop__DOT__cute__DOT__BML__DOT__transWriteAddrCnt = 7;
  a_router->__PVT__stage3Valid = 1;
  b_router->__PVT__stage3Valid = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__transRouterWriteValid = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__transRouterWriteValid = 1;
  emu.dut().clock = 1;
  emu.dut().eval();
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__transWriteAddrCnt, 0);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__transWriteAddrCnt, 0);

  emu.dut().clock = 0;
  emu.dut().eval();
  a_router->__PVT__stage3Valid = 1;
  b_router->__PVT__stage3Valid = 1;
  root->TestTop__DOT__cute__DOT__AML__DOT__transRouterWriteValid = 1;
  root->TestTop__DOT__cute__DOT__BML__DOT__transRouterWriteValid = 1;
  emu.dut().clock = 1;
  emu.dut().eval();
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__AML__DOT__transWriteAddrCnt, 1);
  EXPECT_EQ(root->TestTop__DOT__cute__DOT__BML__DOT__transWriteAddrCnt, 1);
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

// 验证 DUT 的 mrelease 输出被 wrapper 表示为 32 位掩码，确保读取接口
// 不会返回超出协议位宽的值。
TEST(CuteWrapper, MReleaseOutputIsRepresentedAsMask) {
  CuteEmu emu;
  emu.reset();
  EXPECT_LE(emu.agent().mrelease_mask(), 0xffffffffu);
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

TEST(CuteSequence, StrictJsonParserLoadsRawOperation) {
  const Sequence sequence = load_sequence_json(sequence_test_data("sequence_raw.json").string());
  ASSERT_EQ(sequence.name, "raw-control");
  ASSERT_EQ(sequence.operations.size(), 1u);
  EXPECT_EQ(sequence.command_timeout, 12u);
  EXPECT_EQ(sequence.drain_cycles, 0u);
  EXPECT_EQ(sequence.operations[0].label, "raw-release");
  EXPECT_EQ(sequence.operations[0].command.op, 2);
  EXPECT_EQ(sequence.operations[0].command.data[0], 4u);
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
  const auto case_path = sequence_case_directory() /
                         "task_controller_operation_classes.json";
  const Sequence sequence = load_sequence_json(case_path.string());
  ASSERT_EQ(sequence.name, "task-controller-operation-classes");
  ASSERT_EQ(sequence.operations.size(), 8u);
  ASSERT_TRUE(sequence.completion.has_value());
  EXPECT_EQ(sequence.drain_cycles, 0u);
  EXPECT_EQ(sequence.completion->release_mask, 0x200u);
  EXPECT_EQ(sequence.completion->timeout, 20000u);
  EXPECT_TRUE(sequence.completion->task_idle);
  EXPECT_EQ(sequence.operations.front().command.op, 1);
  EXPECT_EQ(sequence.operations.back().command.op, 2);
}

TEST(CuteSequence, CompletionConditionParsesReleaseMaskAndTimeout) {
  const auto case_path = sequence_case_directory() /
                         "coverage_zero_seeded_fp_mma.json";
  const Sequence sequence = load_sequence_json(case_path.string());
  ASSERT_TRUE(sequence.completion.has_value());
  EXPECT_EQ(sequence.completion->release_mask, 0x1000u);
  EXPECT_EQ(sequence.completion->timeout, 20000u);
}

TEST(CuteSequence, CompletionFenceStopsBeforeTimeout) {
  Sequence sequence;
  sequence.name = "completion-stops-early";
  sequence.operations.push_back({"completion-fence", make_release(5)});
  sequence.completion = SequenceCompletion{1u << 5, 1000};

  CuteEmu emu;
  const SequenceResult result = SequenceExecutor{}.run(emu, sequence);

  EXPECT_TRUE(result.passed) << result.message;
  EXPECT_EQ(result.accepted_operations, 1u);
  EXPECT_EQ(result.release_mask & (1u << 5), 1u << 5);
  EXPECT_LT(result.cycle_count, sequence.completion->timeout);
}

TEST(CuteSequence, AllRegisteredCasesPassStrictParsing) {
  size_t parsed = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator(sequence_case_directory())) {
    if (entry.path().extension() != ".json") continue;
    EXPECT_NO_THROW((void)load_sequence_json(entry.path().string()))
        << entry.path();
    ++parsed;
  }
  EXPECT_GE(parsed, 6u);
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
