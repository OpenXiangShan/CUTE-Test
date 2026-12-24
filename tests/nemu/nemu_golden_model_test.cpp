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

TEST(NemuGoldenModel, NegotiatesExtensionsAndFallsBackAfterReopen) {
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(CUTE_TEST_EXTENDED_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
  ASSERT_TRUE(model.uses_testtop_geometry());
  LsuOperation scales;
  scales.target = LsuOperation::Target::kB;
  scales.element_width = LsuOperation::kScaleWidth;
  scales.rows = 128;
  scales.columns = 4;
  ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("scales", scales), 0, &error)) << error;
  MmaOperation mma;
  mma.block_scaled = true;
  mma.is_fp = true;
  mma.source_a_type = mma.source_b_type = 2;
  mma.destination_type = 2;
  ASSERT_TRUE(model.execute(SequenceOperation::from_mma("mxint4", mma), 1, &error)) << error;
  LsuOperation store;
  store.store = true;
  store.element_width = 7;
  ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("trace", store), 2, &error)) << error;
  EXPECT_EQ(memory.bytes[0], 0x53);  // Distinct scaled entry point.
  EXPECT_EQ(memory.bytes[4], 4);
  EXPECT_EQ(memory.bytes[7], 7);
  EXPECT_EQ(memory.bytes[8], 128);
  EXPECT_EQ(memory.bytes[10], 4);
  EXPECT_EQ(memory.bytes[23], 2);

  ASSERT_TRUE(model.open(CUTE_TEST_FAKE_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
  EXPECT_FALSE(model.uses_testtop_geometry());
  EXPECT_FALSE(model.execute(SequenceOperation::from_mma("mxint4", mma), 3, &error));
  EXPECT_FALSE(model.execute(SequenceOperation::from_lsu("packed", store), 4, &error));

  ASSERT_TRUE(model.open(CUTE_TEST_EXTENDED_GOLDEN_MODEL, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTopWithL2)) << error;
  EXPECT_FALSE(model.execute(SequenceOperation::from_mma("mxint4", mma), 5, &error));
  EXPECT_NE(error.find("TestTopWithL2"), std::string::npos);
}

TEST(NemuGoldenModel, RejectsMissingStoreBytesAndRuntimeResets) {
  Sequence sequence;
  LsuOperation store;
  store.store = true;
  store.rows = 1;
  store.columns = 64;  // The fake provider writes only 40 bytes.
  sequence.operations.push_back(SequenceOperation::from_lsu("short-store", store));
  std::vector<SequenceMemoryExpect> expectations;
  std::string error;
  EXPECT_FALSE(generate_nemu_golden_expectations(sequence, CUTE_TEST_FAKE_GOLDEN_MODEL,
                                                &expectations, &error));
  EXPECT_NE(error.find("short-store"), std::string::npos);
  EXPECT_TRUE(expectations.empty());
  sequence.reset_events.emplace_back();
  EXPECT_FALSE(generate_nemu_golden_expectations(sequence, CUTE_TEST_FAKE_GOLDEN_MODEL,
                                                &expectations, &error));
  EXPECT_NE(error.find("runtime reset"), std::string::npos);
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

TEST(NemuGoldenReference, ComputesDefaultProfileFormatsWithRealNemu) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(provider, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
  if (!model.uses_testtop_geometry()) GTEST_SKIP() << "Legacy v1 provider";

  // Each row spans two ReducePE vectors. Integer inputs are all-ones bit
  // patterns; floating inputs and scales encode +1 in the respective format.
  struct Case {
    uint8_t a, b, width;
    uint16_t k;
    bool fp;
    uint8_t scale;
    std::vector<uint8_t> pattern;
    uint32_t expected;
  };
  const Case cases[] = {
      {0, 0, 0, 64, false, 0, {255}, 64 * 255 * 255},
      {4, 0, 0, 64, false, 0, {255}, uint32_t(-64 * 255)},
      {0, 4, 0, 64, false, 0, {255}, uint32_t(-64 * 255)},
      {4, 4, 0, 64, false, 0, {255}, 64},
      {3, 3, 7, 128, false, 0, {255}, 128 * 15 * 15},
      {7, 3, 7, 128, false, 0, {255}, uint32_t(-128 * 15)},
      {3, 7, 7, 128, false, 0, {255}, uint32_t(-128 * 15)},
      {7, 7, 7, 128, false, 0, {255}, 128},
      {0, 0, 0, 64, true, 0, {0x3c}, 0x42800000},
      {4, 4, 0, 64, true, 0, {0x38}, 0x42800000},
      {1, 1, 1, 32, true, 0, {0, 0x3c}, 0x42000000},
      {5, 5, 1, 32, true, 0, {0x80, 0x3f}, 0x42000000},
      {6, 6, 2, 16, true, 0, {0xff, 0x1f, 0x80, 0x3f}, 0x41800000},
      {0, 0, 7, 128, true, 0x38, {0x22}, 0x43000000},
      {1, 1, 7, 128, true, 0x7f, {0x22}, 0x43000000},
      {2, 2, 7, 128, true, 0x7f, {0x44}, 0x43000000},
      {3, 3, 0, 64, true, 0x7f, {0x3c}, 0x42800000},
      {4, 4, 0, 64, true, 0x7f, {0x38}, 0x42800000},
  };
  for (const auto& item : cases) {
    SCOPED_TRACE(::testing::Message() << "types=" << +item.a << ',' << +item.b
                                     << " fp=" << item.fp << " scale=" << +item.scale);
    ASSERT_TRUE(model.reset(&error)) << error;
    for (size_t i = 0; i < 16 * 64; ++i) memory.bytes[i] = item.pattern[i % item.pattern.size()];
    for (size_t i = 0; i < 16 * 8; ++i) memory.bytes[0x1000 + i] = item.scale;
    for (unsigned b = 0; b < 2; ++b) {
      LsuOperation load;
      load.target = b ? LsuOperation::Target::kB : LsuOperation::Target::kA;
      load.matrix = b;
      load.rows = b ? item.k : 8;
      load.columns = b ? 16 : item.k;
      load.element_width = item.width;
      load.stride = 64;
      ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("data", load), b, &error)) << error;
      if (item.scale) {
        load.address = 0x1000;
        load.rows = b ? 16 : 8;
        load.columns = load.stride = 8;
        load.element_width = LsuOperation::kScaleWidth;
        ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("scales", load), b + 2, &error)) << error;
      }
    }
    MmaOperation mma;
    mma.m = 8;
    mma.n = 16;
    mma.k = item.k;
    mma.source_a_type = item.a;
    mma.source_b_type = item.b;
    mma.destination_type = 2;
    mma.is_fp = item.fp;
    mma.block_scaled = item.scale != 0;
    ASSERT_TRUE(model.execute(SequenceOperation::from_mma("compute", mma), 4, &error)) << error;
    LsuOperation store;
    store.store = true;
    store.matrix = mma.destination;
    store.target = LsuOperation::Target::kAcc;
    store.rows = mma.m;
    store.columns = mma.n;
    store.address = 0x2000;
    store.stride = 64;
    store.element_width = 2;
    ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("store", store), 5, &error)) << error;
    for (unsigned i = 0; i < 8 * 64; ++i) {
      EXPECT_EQ(memory.bytes.at(0x2000 + i), uint8_t(item.expected >> (8 * (i % 4))));
    }
  }
}

TEST(NemuGoldenReference, ChecksScalePaddingAndMzeroWithRealNemu) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  std::string error;
  {
    SparseTestMemory memory;
    NemuGoldenModel model;
    ASSERT_TRUE(model.open(provider, &error)) << error;
    ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
    if (!model.uses_testtop_geometry()) GTEST_SKIP() << "Legacy v1 provider";
  }
  Sequence sequence;
  sequence.memory_init.emplace_back();
  sequence.memory_init.back().bytes = {1, 2, 3, 4, 5, 6};
  LsuOperation scale;
  scale.target = LsuOperation::Target::kB;
  scale.matrix = 1;
  scale.rows = 3;
  scale.columns = scale.stride = 2;
  scale.element_width = LsuOperation::kScaleWidth;
  sequence.operations.push_back(SequenceOperation::from_lsu("load", scale));
  scale.store = true;
  scale.address = 0x1000;
  sequence.operations.push_back(SequenceOperation::from_lsu("compact", scale));
  sequence.operations.push_back(SequenceOperation::from_mzero("zero-tr", 1));
  scale.address = 0x2000;
  scale.stride = 64;
  sequence.operations.push_back(SequenceOperation::from_lsu("strided", scale));
  std::vector<SequenceMemoryExpect> rows;
  ASSERT_TRUE(generate_nemu_golden_expectations(sequence, provider, &rows, &error,
                                               GoldenMode::kTestTop)) << error;
  ASSERT_EQ(rows.size(), 6u);
  EXPECT_EQ(rows[0].bytes, (std::vector<uint8_t>{1, 2}));
  EXPECT_EQ(rows[1].bytes, (std::vector<uint8_t>{3, 4}));
  std::vector<uint8_t> tail(60, 0);
  tail[0] = 5;
  tail[1] = 6;
  EXPECT_EQ(rows[2].bytes, tail);
  for (unsigned i = 0; i < 3; ++i) {
    EXPECT_EQ(rows[3 + i].address, 0x2000 + 64 * i);
    EXPECT_EQ(rows[3 + i].bytes, std::vector<uint8_t>(64, 0));
  }
}

TEST(NemuGoldenReference, ReducesWholeVectorsAndWrapsInTestTop) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(provider, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
  if (!model.uses_testtop_geometry()) GTEST_SKIP() << "Legacy v1 provider";

  LsuOperation data;
  data.rows = 16;
  data.columns = data.stride = 64;
  LsuOperation acc = data;
  acc.target = LsuOperation::Target::kAcc;
  acc.element_width = 2;
  acc.address = 0x1000;
  acc.rows = 8;
  acc.columns = 16;
  LsuOperation store = acc;
  store.store = true;
  store.address = 0x2000;
  MmaOperation mma;
  mma.m = 8;
  mma.n = 16;
  mma.destination = 0;
  mma.destination_type = 2;
  mma.saturate = true;
  mma.rounding_mode = 7;
  for (bool fp : {false, true}) {
    // FP16: 1 + two products of 2^-12 * 2^-12 is exactly one FP32 ulp
    // above 1. A seventeenth product must not start another reduction.
    // UINT8: 0x7fffffff + 1 wraps even with the sat control bit set.
    memory.bytes.clear();
    if (fp) {
      memory.bytes[1] = memory.bytes[3] = 0x0c;
      memory.bytes[33] = 0x3c;
      memory.bytes[0x1002] = 0x80;
      memory.bytes[0x1003] = 0x3f;
    } else {
      memory.bytes[0] = 1;
      memory.bytes[0x1000] = memory.bytes[0x1001] = memory.bytes[0x1002] = 0xff;
      memory.bytes[0x1003] = 0x7f;
    }
    for (unsigned reg = 0; reg < 2; ++reg) {
      data.matrix = reg;
      ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("operand", data), reg, &error)) << error;
    }
    mma.is_fp = fp;
    mma.source_a_type = mma.source_b_type = fp ? 1 : 0;
    mma.k = fp ? 17 : 32;
    ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("acc", acc), 2, &error)) << error;
    ASSERT_TRUE(model.execute(SequenceOperation::from_mma("mma", mma), 3, &error)) << error;
    ASSERT_TRUE(model.execute(SequenceOperation::from_lsu("store", store), 4, &error)) << error;
    const std::vector<uint8_t> expected = fp ? std::vector<uint8_t>{1, 0, 0x80, 0x3f}
                                             : std::vector<uint8_t>{0, 0, 0, 0x80};
    EXPECT_EQ(memory.get(0x2000, 4), expected);
  }
}

TEST(NemuGoldenReference, PackedTransposePreservesOddNibbleAndRejectsOverflow) {
  const char* provider = std::getenv("NEMU_GOLDEN_LIB");
  ASSERT_NE(provider, nullptr);
  SparseTestMemory memory;
  NemuGoldenModel model;
  std::string error;
  ASSERT_TRUE(model.open(provider, &error)) << error;
  ASSERT_TRUE(model.initialize(callbacks_for(&memory), &error, GoldenMode::kTestTop)) << error;
  if (!model.uses_testtop_geometry()) GTEST_SKIP() << "Legacy v1 provider";
  LsuOperation op;
  op.store = true;
  op.rows = 2;
  op.columns = 128;
  op.stride = 64;
  op.element_width = 7;
  op.address = (uint64_t{1} << 48) - 64;
  EXPECT_FALSE(model.execute(SequenceOperation::from_lsu("overflow", op), 0, &error));
  EXPECT_TRUE(memory.bytes.empty());  // Check the whole transfer before writing row 0.
  op.address = 0;
  op.columns = 127;
  EXPECT_FALSE(model.execute(SequenceOperation::from_lsu("partial", op), 1, &error));
  model.close();

  Sequence sequence;
  sequence.memory_init.emplace_back();
  sequence.memory_init.back().bytes = {0x41, 0x52, 0x63};
  sequence.memory_init.emplace_back();
  sequence.memory_init.back().address = 0x100;
  sequence.memory_init.back().bytes = {0, 0xa0, 0, 0xb0};
  op.store = false;
  op.transpose = true;
  op.columns = 3;
  op.stride = 1;
  sequence.operations.push_back(SequenceOperation::from_lsu("load", op));
  op.store = true;
  op.transpose = false;
  op.address = 0x100;
  op.stride = 2;
  sequence.operations.push_back(SequenceOperation::from_lsu("store", op));
  std::vector<SequenceMemoryExpect> rows;
  ASSERT_TRUE(generate_nemu_golden_expectations(sequence, provider, &rows, &error)) << error;
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].bytes, (std::vector<uint8_t>{0x21, 0xa3}));
  EXPECT_EQ(rows[1].bytes, (std::vector<uint8_t>{0x54, 0xb6}));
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
