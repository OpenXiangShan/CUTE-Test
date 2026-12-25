#include "nemu_golden_model_api.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr size_t kTraceSize = 40;

cute_nemu_golden_memory_callbacks_t callbacks;
bool initialized = false;
uint8_t trace_bytes[kTraceSize];
char error_message[160];

int32_t fail(const char* message) {
  std::snprintf(error_message, sizeof(error_message), "%s", message);
  return -1;
}

bool valid_size(uint32_t actual, size_t expected) {
  if (actual == expected) return true;
  fail("fake provider received an incompatible operation struct");
  return false;
}

void put_u16(size_t offset, uint16_t value) {
  trace_bytes[offset] = static_cast<uint8_t>(value);
  trace_bytes[offset + 1] = static_cast<uint8_t>(value >> 8);
}

void put_u64(size_t offset, uint64_t value) {
  for (size_t byte = 0; byte < sizeof(value); ++byte) {
    trace_bytes[offset + byte] = static_cast<uint8_t>(value >> (byte * 8));
  }
}

}  // namespace

extern "C" uint32_t cute_nemu_golden_abi_version(void) {
  return CUTE_NEMU_GOLDEN_ABI_VERSION;
}

extern "C" int32_t cute_nemu_golden_initialize(
    const cute_nemu_golden_memory_callbacks_t* value) {
  if (value == nullptr || value->struct_size != sizeof(*value) ||
      value->abi_version != CUTE_NEMU_GOLDEN_ABI_VERSION ||
      value->read == nullptr || value->write == nullptr) {
    return fail("fake provider received invalid initialization callbacks");
  }
  callbacks = *value;
  initialized = true;
  std::memset(trace_bytes, 0, sizeof(trace_bytes));
  error_message[0] = '\0';
  return 0;
}

extern "C" int32_t cute_nemu_golden_reset(void) {
  if (!initialized) return fail("fake provider is not initialized");
  std::memset(trace_bytes, 0, sizeof(trace_bytes));
  error_message[0] = '\0';
  return 0;
}

extern "C" int32_t cute_nemu_golden_execute_lsu(
    const cute_nemu_golden_lsu_operation_t* operation) {
  if (!initialized) return fail("fake provider is not initialized");
  if (operation == nullptr ||
      !valid_size(operation->struct_size, sizeof(*operation))) {
    return -1;
  }
  if (!operation->store) {
    if (callbacks.read(callbacks.opaque, operation->address, trace_bytes, 1) !=
        0) {
      return fail("fake provider memory read failed");
    }
    trace_bytes[1] = operation->transpose;
    trace_bytes[2] = operation->target;
    trace_bytes[3] = operation->matrix;
    trace_bytes[4] = operation->element_width;
    put_u16(8, operation->rows);
    put_u16(10, operation->columns);
    put_u64(12, operation->stride);
    return 0;
  }

  trace_bytes[5] = operation->matrix;
  trace_bytes[6] = operation->target;
  trace_bytes[7] = operation->element_width;
  trace_bytes[37] = operation->transpose;
  trace_bytes[38] = static_cast<uint8_t>(operation->rows);
  trace_bytes[39] = static_cast<uint8_t>(operation->columns);
  if (callbacks.write(callbacks.opaque, operation->address, trace_bytes,
                      sizeof(trace_bytes)) != 0) {
    return fail("fake provider memory write failed");
  }
  return 0;
}

extern "C" int32_t cute_nemu_golden_execute_mma(
    const cute_nemu_golden_mma_operation_t* operation) {
  if (!initialized) return fail("fake provider is not initialized");
  if (operation == nullptr ||
      !valid_size(operation->struct_size, sizeof(*operation))) {
    return -1;
  }
  trace_bytes[20] = operation->destination;
  trace_bytes[21] = operation->source_a;
  trace_bytes[22] = operation->source_b;
  trace_bytes[23] = operation->source_a_type;
  trace_bytes[24] = operation->source_b_type;
  trace_bytes[25] = operation->destination_type;
  trace_bytes[26] = operation->is_fp;
  trace_bytes[27] = operation->saturate;
  trace_bytes[28] = operation->rounding_mode;
  put_u16(29, operation->m);
  put_u16(31, operation->n);
  put_u16(33, operation->k);
  return 0;
}

extern "C" int32_t cute_nemu_golden_execute_mzero(
    const cute_nemu_golden_mzero_operation_t* operation) {
  if (!initialized) return fail("fake provider is not initialized");
  if (operation == nullptr ||
      !valid_size(operation->struct_size, sizeof(*operation))) {
    return -1;
  }
  trace_bytes[35] = operation->matrix;
  return 0;
}

extern "C" int32_t cute_nemu_golden_execute_release(
    const cute_nemu_golden_release_operation_t* operation) {
  if (!initialized) return fail("fake provider is not initialized");
  if (operation == nullptr ||
      !valid_size(operation->struct_size, sizeof(*operation))) {
    return -1;
  }
  trace_bytes[36] = operation->sync_read;
  return 0;
}

extern "C" const char* cute_nemu_golden_last_error(void) {
  return error_message;
}

extern "C" void cute_nemu_golden_destroy(void) {
  initialized = false;
  callbacks = {};
}

#ifdef CUTE_FAKE_GOLDEN_EXTENSIONS
extern "C" uint64_t cute_nemu_golden_capabilities(void) {
  return CUTE_NEMU_GOLDEN_CAP_SCALE_LSU | CUTE_NEMU_GOLDEN_CAP_SCALED_MMA |
         CUTE_NEMU_GOLDEN_CAP_PACKED_E4 | CUTE_NEMU_GOLDEN_CAP_TESTTOP;
}

extern "C" int32_t cute_nemu_golden_initialize_testtop(
    const cute_nemu_golden_memory_callbacks_t* value) {
  return cute_nemu_golden_initialize(value);
}

extern "C" int32_t cute_nemu_golden_execute_scaled_mma(
    const cute_nemu_golden_mma_operation_t* op) {
  const int32_t result = cute_nemu_golden_execute_mma(op);
  if (result == 0) trace_bytes[0] = 0x53;
  return result;
}
#endif
