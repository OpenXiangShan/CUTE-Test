#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

#include "nemu_golden_model.h"
#include "nemu_golden_model_api.h"
#include "nemu_golden_reference.h"

#ifndef CUTE_TEST_FAKE_GOLDEN_MODEL
#error "CUTE_TEST_FAKE_GOLDEN_MODEL must name the fake provider shared object"
#endif
#ifndef CUTE_TEST_DATA_DIRECTORY
#error "CUTE_TEST_DATA_DIRECTORY must name the test data directory"
#endif

namespace cute {
namespace verification {
namespace {

class SparseTestMemory {
 public:
  bool read(uint64_t address, uint8_t* destination, size_t size) {
    last_read_address = address;
    for (size_t index = 0; index < size; ++index) {
      const auto found = bytes.find(address + index);
      destination[index] = found == bytes.end() ? 0 : found->second;
    }
    return allow_reads;
  }

  bool write(uint64_t address, const uint8_t* source, size_t size) {
    last_write_address = address;
    for (size_t index = 0; index < size; ++index) {
      bytes[address + index] = source[index];
    }
    return allow_writes;
  }

  std::vector<uint8_t> get(uint64_t address, size_t size) const {
    std::vector<uint8_t> result(size, 0);
    for (size_t index = 0; index < size; ++index) {
      const auto found = bytes.find(address + index);
      if (found != bytes.end()) result[index] = found->second;
    }
    return result;
  }

  std::unordered_map<uint64_t, uint8_t> bytes;
  uint64_t last_read_address = 0;
  uint64_t last_write_address = 0;
  bool allow_reads = true;
  bool allow_writes = true;
};

GoldenMemoryCallbacks callbacks_for(SparseTestMemory* memory) {
  GoldenMemoryCallbacks callbacks;
  callbacks.read = [memory](uint64_t address, uint8_t* destination,
                            size_t size) {
    return memory->read(address, destination, size);
  };
  callbacks.write = [memory](uint64_t address, const uint8_t* source,
                             size_t size) {
    return memory->write(address, source, size);
  };
  return callbacks;
}

void put_u16(std::vector<uint8_t>* bytes, size_t offset, uint16_t value) {
  (*bytes)[offset] = static_cast<uint8_t>(value);
  (*bytes)[offset + 1] = static_cast<uint8_t>(value >> 8);
}

void put_u64(std::vector<uint8_t>* bytes, size_t offset, uint64_t value) {
  for (size_t byte = 0; byte < sizeof(value); ++byte) {
    (*bytes)[offset + byte] = static_cast<uint8_t>(value >> (byte * 8));
  }
}

TEST(NemuGoldenModel, ForwardsSemanticOperationsAndMemoryCallbacks) {
  constexpr uint64_t kInputAddress = 0x800000000123ULL;
  constexpr uint64_t kOutputAddress = 0x800000100040ULL;
  SparseTestMemory memory;
  memory.bytes[kInputAddress] = 0x5a;

  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;
  ASSERT_TRUE(model.reset(&error)) << error;

  LsuOperation load;
  load.address = kInputAddress;
  load.stride = 0x123456789abcULL;
  load.rows = 258;
  load.columns = 129;
  load.transpose = true;
  load.target = LsuOperation::Target::kB;
  load.matrix = 3;
  load.element_width = 2;
  ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("load-b", load), 0,
                            &error))
      << error;

  MmaOperation mma;
  mma.m = 258;
  mma.n = 129;
  mma.k = 64;
  mma.source_a = 1;
  mma.source_b = 3;
  mma.destination = 2;
  mma.source_a_type = 4;
  mma.source_b_type = 5;
  mma.destination_type = 2;
  mma.is_fp = true;
  mma.saturate = true;
  mma.rounding_mode = 6;
  ASSERT_TRUE(model.execute(SequenceOperation::from_mma("compute", mma), 1,
                            &error))
      << error;
  ASSERT_TRUE(
      model.execute(SequenceOperation::from_mzero("zero-c", 6), 2, &error))
      << error;
  ASSERT_TRUE(model.execute(
      SequenceOperation::from_release("release", 31), 3, &error))
      << error;

  LsuOperation store;
  store.store = true;
  store.address = kOutputAddress;
  store.stride = 512;
  store.rows = 8;
  store.columns = 128;
  store.target = LsuOperation::Target::kAcc;
  store.matrix = 2;
  store.element_width = 2;
  ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("store-c", store), 4,
                            &error))
      << error;

  std::vector<uint8_t> expected(40, 0);
  expected[0] = 0x5a;
  expected[1] = 1;
  expected[2] = CUTE_NEMU_GOLDEN_TARGET_B;
  expected[3] = 3;
  expected[4] = 2;
  expected[5] = 2;
  expected[6] = CUTE_NEMU_GOLDEN_TARGET_ACC;
  expected[7] = 2;
  put_u16(&expected, 8, 258);
  put_u16(&expected, 10, 129);
  put_u64(&expected, 12, load.stride);
  expected[20] = 2;
  expected[21] = 1;
  expected[22] = 3;
  expected[23] = 4;
  expected[24] = 5;
  expected[25] = 2;
  expected[26] = 1;
  expected[27] = 1;
  expected[28] = 6;
  put_u16(&expected, 29, 258);
  put_u16(&expected, 31, 129);
  put_u16(&expected, 33, 64);
  expected[35] = 6;
  expected[36] = 31;
  expected[38] = 8;
  expected[39] = 128;

  EXPECT_EQ(memory.last_read_address, kInputAddress);
  EXPECT_EQ(memory.last_write_address, kOutputAddress);
  EXPECT_EQ(memory.get(kOutputAddress, expected.size()), expected);
}

TEST(NemuGoldenModel, ReportsMemoryCallbackFailureWithOperationContext) {
  SparseTestMemory memory;
  memory.allow_reads = false;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  LsuOperation load;
  load.address = 0x1234;
  EXPECT_FALSE(model.execute(SequenceOperation::from_lsu("bad-load", load),
                             7, &error));
  EXPECT_NE(error.find("operation 7 ('bad-load') LSU"), std::string::npos);
  EXPECT_NE(error.find("memory read callback failed at 0x1234"),
            std::string::npos);
}

TEST(NemuGoldenModel, RejectsScalingUnsupportedByProviderAbi) {
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  LsuOperation scales;
  scales.element_width = LsuOperation::kScaleWidth;
  EXPECT_FALSE(model.execute(SequenceOperation::from_lsu("scales", scales), 0, &error));
  EXPECT_NE(error.find("scale transfers"), std::string::npos);
  MmaOperation mma;
  mma.block_scaled = true;
  EXPECT_FALSE(model.execute(SequenceOperation::from_mma("scaled", mma), 1, &error));
  EXPECT_NE(error.find("block-scaled MMA"), std::string::npos);
}

TEST(NemuGoldenModel, RejectsRawOperationsBeforeCallingProvider) {
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  AmuCtrl raw;
  raw.op = 2;
  EXPECT_FALSE(model.execute(SequenceOperation::from_raw("raw", raw), 2,
                             &error));
  EXPECT_NE(error.find("not supported by the semantic golden model"),
            std::string::npos);
}

TEST(NemuGoldenModel, AcceptsRawTaskWindowNoOp) {
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  AmuCtrl raw;
  raw.op = 3;
  raw.data.fill(0xffffffffu);
  EXPECT_TRUE(model.execute(SequenceOperation::from_raw("task-no-op", raw),
                            2, &error))
      << error;
}

TEST(NemuGoldenModel, DecodesRawMzeroBeforeCallingProvider) {
  constexpr uint64_t kOutputAddress = 0x2000;
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  AmuCtrl raw;
  raw.op = 3;
  raw.data[0] = 0x1b8u | (11u << 9);
  ASSERT_TRUE(model.execute(SequenceOperation::from_raw("raw-mzero", raw),
                            2, &error))
      << error;

  LsuOperation store;
  store.store = true;
  store.address = kOutputAddress;
  ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("trace", store), 3,
                            &error))
      << error;
  EXPECT_EQ(memory.get(kOutputAddress, 40)[35], 11u);
}

TEST(NemuGoldenModel, RejectsValuesThatTheDutEncodingWouldTruncate) {
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error)) << error;

  LsuOperation load;
  load.address = uint64_t{1} << 48;
  EXPECT_FALSE(model.execute(
      SequenceOperation::from_lsu("wide-address", load), 3, &error));
  EXPECT_NE(error.find("operation 3 ('wide-address') LSU"), std::string::npos);
  EXPECT_NE(error.find("exceeds the 48-bit CUTE encoding"), std::string::npos);
}

TEST(NemuGoldenModel, RequiresACompleteMemoryInterface) {
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  EXPECT_FALSE(model.initialize(GoldenMemoryCallbacks{}, &error));
  EXPECT_NE(error.find("read and write callbacks are required"),
            std::string::npos);
}

TEST(NemuGoldenModel, AllowsOnlyOneInitializedModelPerProcess) {
  SparseTestMemory memory;
  NemuGoldenModel first;
  NemuGoldenModel second;
  std::string error;
  ASSERT_TRUE(first.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(second.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;

  ASSERT_TRUE(first.initialize(callbacks_for(&memory), &error)) << error;
  EXPECT_FALSE(second.initialize(callbacks_for(&memory), &error));
  EXPECT_NE(error.find("already initialized"), std::string::npos);

  first.close();
  EXPECT_TRUE(second.initialize(callbacks_for(&memory), &error)) << error;
}

TEST(NemuGoldenModel, ReportsDynamicLibraryLoadFailure) {
  NemuGoldenModel model;
  std::string error;
  EXPECT_FALSE(model.open("/definitely/missing/cute-nemu-golden.so", &error));
  EXPECT_NE(error.find("could not load NEMU golden provider"),
            std::string::npos);
}

TEST(NemuGoldenReference, GeneratesIntegerStoreExpectationsWithRealNemu) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  constexpr uint64_t kAAddress = 0x800000001000ULL;
  constexpr uint64_t kBAddress = 0x800000002000ULL;
  constexpr uint64_t kOutputAddress = 0x800000003000ULL;

  Sequence sequence;
  sequence.name = "real-nemu-integer-smoke";
  sequence.memory_init.push_back(
      SequenceMemoryInit{kAAddress, {1, 2, 3, 4, 5, 6}});
  // B is supplied in the N x K layout consumed by CUTE's B loader.
  sequence.memory_init.push_back(
      SequenceMemoryInit{kBAddress, {7, 8, 9, 10, 11, 12}});

  LsuOperation load_a;
  load_a.target = LsuOperation::Target::kA;
  load_a.matrix = 0;
  load_a.address = kAAddress;
  load_a.stride = 3;
  load_a.rows = 2;
  load_a.columns = 3;
  sequence.operations.push_back(
      SequenceOperation::from_lsu("load-a", load_a));

  LsuOperation load_b;
  load_b.target = LsuOperation::Target::kB;
  load_b.matrix = 1;
  load_b.address = kBAddress;
  load_b.stride = 3;
  load_b.rows = 3;
  load_b.columns = 2;
  sequence.operations.push_back(
      SequenceOperation::from_lsu("load-b", load_b));
  sequence.operations.push_back(
      SequenceOperation::from_mzero("zero-c", 4));

  MmaOperation mma;
  mma.m = 2;
  mma.n = 2;
  mma.k = 3;
  mma.source_a = 0;
  mma.source_b = 1;
  mma.destination = 0;
  mma.source_a_type = 0;
  mma.source_b_type = 0;
  mma.destination_type = 2;
  sequence.operations.push_back(
      SequenceOperation::from_mma("u8-mma", mma));

  LsuOperation store;
  store.store = true;
  store.target = LsuOperation::Target::kAcc;
  store.matrix = 0;
  store.address = kOutputAddress;
  store.stride = 8;
  store.rows = 2;
  store.columns = 2;
  store.element_width = 2;
  sequence.operations.push_back(
      SequenceOperation::from_lsu("store-c", store));
  sequence.operations.push_back(
      SequenceOperation::from_release("release", 3));

  std::vector<SequenceMemoryExpect> expectations;
  std::string error;
  ASSERT_TRUE(generate_nemu_golden_expectations(
      sequence, provider, &expectations, &error))
      << error;
  ASSERT_EQ(expectations.size(), 2u);
  EXPECT_EQ(expectations[0].address, kOutputAddress);
  EXPECT_EQ(expectations[0].bytes,
            (std::vector<uint8_t>{50, 0, 0, 0, 68, 0, 0, 0}));
  EXPECT_EQ(expectations[1].address, kOutputAddress + 8);
  EXPECT_EQ(expectations[1].bytes,
            (std::vector<uint8_t>{122, 0, 0, 0, 167, 0, 0, 0}));
}

TEST(NemuGoldenReference, TransposesGoldenLoadsWithRealNemu) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  constexpr uint64_t kInputAddress = 0x800000004000ULL;
  constexpr uint64_t kOutputAddress = 0x800000005000ULL;

  Sequence sequence;
  sequence.name = "real-nemu-transpose-smoke";
  sequence.memory_init.push_back(
      SequenceMemoryInit{kInputAddress, {1, 2, 3, 4, 5, 6}});

  LsuOperation load;
  load.target = LsuOperation::Target::kA;
  load.address = kInputAddress;
  load.stride = 2;
  load.rows = 2;
  load.columns = 3;
  load.transpose = true;
  sequence.operations.push_back(
      SequenceOperation::from_lsu("transpose-load-a", load));

  LsuOperation store;
  store.store = true;
  store.target = LsuOperation::Target::kA;
  store.address = kOutputAddress;
  store.stride = 3;
  store.rows = 2;
  store.columns = 3;
  sequence.operations.push_back(
      SequenceOperation::from_lsu("store-a", store));

  std::vector<SequenceMemoryExpect> expectations;
  std::string error;
  ASSERT_TRUE(generate_nemu_golden_expectations(
      sequence, provider, &expectations, &error))
      << error;
  ASSERT_EQ(expectations.size(), 2u);
  EXPECT_EQ(expectations[0].bytes, (std::vector<uint8_t>{1, 3, 5}));
  EXPECT_EQ(expectations[1].bytes, (std::vector<uint8_t>{2, 4, 6}));
}

TEST(SequenceOperation, SemanticOperationIsTheEncodingSourceOfTruth) {
  MmaOperation mma;
  mma.destination = 7;
  mma.source_a = 3;
  mma.source_b = 2;
  mma.rounding_mode = 4;
  const SequenceOperation operation =
      SequenceOperation::from_mma("semantic-mma", mma);

  EXPECT_EQ(operation.kind, SequenceOperationKind::kMma);
  EXPECT_EQ(operation.mma.destination, 7);
  EXPECT_EQ(operation.encode().data, make_mma(mma).data);
}

TEST(SequenceOperation, ParserPreservesDecodedSemanticOperations) {
  const Sequence sequence = load_sequence_json(
      std::string(CUTE_TEST_DATA_DIRECTORY) +
      "/task_controller_operation_classes.json");
  ASSERT_EQ(sequence.operations.size(), 8u);

  EXPECT_EQ(sequence.operations[0].kind, SequenceOperationKind::kLsu);
  EXPECT_EQ(sequence.operations[0].lsu.target, LsuOperation::Target::kA);
  EXPECT_EQ(sequence.operations[0].lsu.address, 0x1000u);
  EXPECT_EQ(sequence.operations[0].encode().data,
            make_lsu(sequence.operations[0].lsu).data);

  EXPECT_EQ(sequence.operations[4].kind, SequenceOperationKind::kMzero);
  EXPECT_EQ(sequence.operations[4].mzero.matrix, 3u);
  EXPECT_EQ(sequence.operations[6].kind, SequenceOperationKind::kMma);
  EXPECT_EQ(sequence.operations[6].mma.source_b, 1u);
  EXPECT_EQ(sequence.operations[7].kind, SequenceOperationKind::kRelease);
  EXPECT_EQ(sequence.operations[7].release.sync_read, 9u);
}

}  // namespace
}  // namespace verification
}  // namespace cute
