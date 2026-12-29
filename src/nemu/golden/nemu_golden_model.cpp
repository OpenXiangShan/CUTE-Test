#include "nemu_golden_model.h"

#include <dlfcn.h>

#include <cstring>
#include <exception>
#include <limits>
#include <mutex>
#include <sstream>
#include <utility>

#include "nemu_golden_model_api.h"

namespace cute {
namespace verification {
namespace {

std::mutex active_model_mutex;
const NemuGoldenModel* active_model = nullptr;

void set_error(std::string* error, const std::string& message) {
  if (error != nullptr) *error = message;
}

template <typename Function>
bool load_symbol(void* library, const char* name, Function* function,
                 std::string* error) {
  if (sizeof(*function) != sizeof(void*)) {
    set_error(error, "function pointer size is incompatible with dlsym");
    return false;
  }
  dlerror();
  void* symbol = dlsym(library, name);
  const char* load_error = dlerror();
  if (load_error != nullptr) {
    set_error(error, std::string("NEMU golden provider is missing '") + name +
                         "': " + load_error);
    return false;
  }
  std::memcpy(function, &symbol, sizeof(symbol));
  return true;
}

const char* operation_name(SequenceOperationKind kind) {
  switch (kind) {
    case SequenceOperationKind::kLsu:
      return "LSU";
    case SequenceOperationKind::kMma:
      return "MMA";
    case SequenceOperationKind::kMzero:
      return "MZERO";
    case SequenceOperationKind::kRelease:
      return "RELEASE";
    case SequenceOperationKind::kRawAmuCtrl:
      return "RAW_AMU_CTRL";
  }
  return "UNKNOWN";
}

std::string operation_prefix(const SequenceOperation& operation,
                             size_t operation_index) {
  std::ostringstream message;
  message << "operation " << operation_index;
  if (!operation.label.empty()) message << " ('" << operation.label << "')";
  message << ' ' << operation_name(operation.kind);
  return message.str();
}

bool validate_operation(const SequenceOperation& operation, uint64_t capabilities, GoldenMode mode,
                        const std::string& prefix, std::string* error) {
  constexpr uint64_t kMaximumAddress = (uint64_t{1} << 48) - 1;
  switch (operation.kind) {
    case SequenceOperationKind::kLsu:
      if (mode == GoldenMode::kTestTopWithL2 && operation.lsu.element_width == LsuOperation::kScaleWidth) {
        set_error(error, prefix + " TestTopWithL2 does not enable scale transfers");
        return false;
      }
      if (operation.lsu.element_width == LsuOperation::kScaleWidth &&
          !(capabilities & CUTE_NEMU_GOLDEN_CAP_SCALE_LSU)) {
        set_error(error, prefix + " scale transfers are not supported by NEMU Golden");
        return false;
      }
      if (operation.lsu.element_width == 7 &&
          !(capabilities & CUTE_NEMU_GOLDEN_CAP_PACKED_E4)) {
        set_error(error, prefix + " provider does not support packed e4 transfers");
        return false;
      }
      if (operation.lsu.address > kMaximumAddress) {
        set_error(error, prefix + " address exceeds the 48-bit CUTE encoding");
        return false;
      }
      if (operation.lsu.stride > kMaximumAddress) {
        set_error(error, prefix + " stride exceeds the 48-bit CUTE encoding");
        return false;
      }
      if (operation.lsu.rows > 511 || operation.lsu.columns > 511 ||
          operation.lsu.matrix > 15 || operation.lsu.element_width > 7) {
        set_error(error, prefix + " contains a field outside the CUTE LSU encoding");
        return false;
      }
      switch (operation.lsu.target) {
        case LsuOperation::Target::kA:
        case LsuOperation::Target::kB:
        case LsuOperation::Target::kAcc:
          return true;
      }
      set_error(error, prefix + " contains an invalid matrix target");
      return false;
    case SequenceOperationKind::kMma:
      if (mode == GoldenMode::kTestTopWithL2 &&
          (operation.mma.block_scaled || (operation.mma.is_fp ? operation.mma.source_a_type == 6
                                                             : (operation.mma.source_a_type & 3) == 3))) {
        set_error(error, prefix + " TestTopWithL2 does not enable block-scaled, TF32 or INT4 MMA");
        return false;
      }
      if (operation.mma.block_scaled && !(capabilities & CUTE_NEMU_GOLDEN_CAP_SCALED_MMA)) {
        set_error(error, prefix + " block-scaled MMA is not supported by NEMU Golden");
        return false;
      }
      // Legacy v1 providers have no capability query. Preserve their existing
      // ordinary MMA dispatch and let the provider report unsupported types.
      if (capabilities && !operation.mma.block_scaled) {
        if (operation.mma.is_fp && !(capabilities & CUTE_NEMU_GOLDEN_CAP_FLOAT_MMA)) {
          set_error(error, prefix + " provider does not support floating-point MMA");
          return false;
        }
        if (!operation.mma.is_fp && (operation.mma.source_a_type & 3) == 3 &&
            !(capabilities & CUTE_NEMU_GOLDEN_CAP_INT4)) {
          set_error(error, prefix + " provider does not support INT4 MMA");
          return false;
        }
      }
      if (operation.mma.m > 511 || operation.mma.n > 511 ||
          operation.mma.k > 511 || operation.mma.source_a > 15 ||
          operation.mma.source_b > 15 || operation.mma.destination > 15 ||
          operation.mma.source_a_type > 7 ||
          operation.mma.source_b_type > 7 ||
          operation.mma.destination_type > 7 ||
          operation.mma.rounding_mode > 7) {
        set_error(error, prefix + " contains a field outside the CUTE MMA encoding");
        return false;
      }
      return true;
    case SequenceOperationKind::kMzero:
      if (operation.mzero.matrix > 15) {
        set_error(error,
                  prefix + " matrix selector exceeds the CUTE mzero encoding");
        return false;
      }
      return true;
    case SequenceOperationKind::kRelease:
      if (operation.release.sync_read >= kMsyncCount) {
        set_error(error,
                  prefix + " sync_read exceeds the CUTE release encoding");
        return false;
      }
      return true;
    case SequenceOperationKind::kRawAmuCtrl:
      return true;
  }
  set_error(error, prefix + " has an unknown operation kind");
  return false;
}

}  // namespace

class NemuGoldenModel::Impl {
 public:
  using AbiVersion = uint32_t (*)(void);
  using Capabilities = uint64_t (*)(void);
  using Initialize = int32_t (*)(const cute_nemu_golden_memory_callbacks_t*);
  using Reset = int32_t (*)(void);
  using ExecuteLsu = int32_t (*)(const cute_nemu_golden_lsu_operation_t*);
  using ExecuteMma = int32_t (*)(const cute_nemu_golden_mma_operation_t*);
  using ExecuteMzero = int32_t (*)(const cute_nemu_golden_mzero_operation_t*);
  using ExecuteRelease = int32_t (*)(const cute_nemu_golden_release_operation_t*);
  using LastError = const char* (*)(void);
  using Destroy = void (*)(void);

  static int32_t read_memory(void* opaque, uint64_t address,
                             uint8_t* destination, uint64_t size) {
    Impl* self = static_cast<Impl*>(opaque);
    if (self == nullptr || destination == nullptr ||
        size > std::numeric_limits<size_t>::max()) {
      return -1;
    }
    try {
      if (!self->callbacks_.read(
              address, destination, static_cast<size_t>(size))) {
        self->callback_error_ = memory_error("read", address, size);
        return -1;
      }
    } catch (const std::exception& error) {
      self->callback_error_ = std::string("memory read callback threw: ") +
                              error.what();
      return -1;
    } catch (...) {
      self->callback_error_ = "memory read callback threw an unknown exception";
      return -1;
    }
    return 0;
  }

  static int32_t write_memory(void* opaque, uint64_t address,
                              const uint8_t* source, uint64_t size) {
    Impl* self = static_cast<Impl*>(opaque);
    if (self == nullptr || source == nullptr ||
        size > std::numeric_limits<size_t>::max()) {
      return -1;
    }
    try {
      if (!self->callbacks_.write(address, source, static_cast<size_t>(size))) {
        self->callback_error_ = memory_error("write", address, size);
        return -1;
      }
    } catch (const std::exception& error) {
      self->callback_error_ = std::string("memory write callback threw: ") +
                              error.what();
      return -1;
    } catch (...) {
      self->callback_error_ = "memory write callback threw an unknown exception";
      return -1;
    }
    return 0;
  }

  static std::string memory_error(const char* action, uint64_t address,
                                  uint64_t size) {
    std::ostringstream message;
    message << "memory " << action << " callback failed at 0x" << std::hex
            << address << " for " << std::dec << size << " byte(s)";
    return message.str();
  }

  std::string provider_error() const {
    const char* message = last_error_ == nullptr ? nullptr : last_error_();
    return message == nullptr || *message == '\0'
               ? std::string("NEMU golden provider returned an error")
               : std::string(message);
  }

  bool finish_call(int32_t status, const std::string& prefix,
                   std::string* error) {
    if (!callback_error_.empty()) {
      set_error(error, prefix + " failed: " + callback_error_);
      return false;
    }
    if (status != 0) {
      set_error(error, prefix + " failed: " + provider_error());
      return false;
    }
    return true;
  }

  void clear_symbols() {
    capabilities_ = 0;
    mode_ = GoldenMode::kSemantic;
    initialize_testtop_ = nullptr;
    execute_scaled_mma_ = nullptr;
    abi_version_ = nullptr;
    initialize_ = nullptr;
    reset_ = nullptr;
    execute_lsu_ = nullptr;
    execute_mma_ = nullptr;
    execute_mzero_ = nullptr;
    execute_release_ = nullptr;
    last_error_ = nullptr;
    destroy_ = nullptr;
  }

  void* library_ = nullptr;
  bool initialized_ = false;
  GoldenMode mode_ = GoldenMode::kSemantic;
  uint64_t capabilities_ = 0;
  GoldenMemoryCallbacks callbacks_;
  std::string callback_error_;
  AbiVersion abi_version_ = nullptr;
  Initialize initialize_ = nullptr;
  Initialize initialize_testtop_ = nullptr;
  Reset reset_ = nullptr;
  ExecuteLsu execute_lsu_ = nullptr;
  ExecuteMma execute_mma_ = nullptr;
  ExecuteMma execute_scaled_mma_ = nullptr;
  ExecuteMzero execute_mzero_ = nullptr;
  ExecuteRelease execute_release_ = nullptr;
  LastError last_error_ = nullptr;
  Destroy destroy_ = nullptr;
};

NemuGoldenModel::NemuGoldenModel() : impl_(new Impl) {}

NemuGoldenModel::~NemuGoldenModel() {
  close();
  delete impl_;
}

bool NemuGoldenModel::open(const std::string& library_path,
                           std::string* error) {
  close();
  if (library_path.empty()) {
    set_error(error, "NEMU golden provider path must not be empty");
    return false;
  }

  impl_->library_ = dlopen(library_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (impl_->library_ == nullptr) {
    const char* message = dlerror();
    set_error(error, std::string("could not load NEMU golden provider '") +
                         library_path + "': " +
                         (message == nullptr ? "unknown dlopen error" : message));
    return false;
  }

  const bool loaded =
      load_symbol(impl_->library_, "cute_nemu_golden_abi_version",
                  &impl_->abi_version_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_initialize",
                  &impl_->initialize_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_reset", &impl_->reset_,
                  error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_execute_lsu",
                  &impl_->execute_lsu_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_execute_mma",
                  &impl_->execute_mma_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_execute_mzero",
                  &impl_->execute_mzero_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_execute_release",
                  &impl_->execute_release_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_last_error",
                  &impl_->last_error_, error) &&
      load_symbol(impl_->library_, "cute_nemu_golden_destroy",
                  &impl_->destroy_, error);
  if (!loaded) {
    close();
    return false;
  }

  const uint32_t provider_version = impl_->abi_version_();
  if (provider_version != CUTE_NEMU_GOLDEN_ABI_VERSION) {
    std::ostringstream message;
    message << "NEMU golden ABI version mismatch: wrapper requires "
            << CUTE_NEMU_GOLDEN_ABI_VERSION << ", provider supplies "
            << provider_version;
    set_error(error, message.str());
    close();
    return false;
  }
  Impl::Capabilities query = nullptr;
  if (load_symbol(impl_->library_, "cute_nemu_golden_capabilities", &query, nullptr)) {
    impl_->capabilities_ = query();
    if (((impl_->capabilities_ & CUTE_NEMU_GOLDEN_CAP_SCALED_MMA) &&
         !load_symbol(impl_->library_, "cute_nemu_golden_execute_scaled_mma",
                      &impl_->execute_scaled_mma_, error)) ||
        ((impl_->capabilities_ & CUTE_NEMU_GOLDEN_CAP_TESTTOP) &&
         !load_symbol(impl_->library_, "cute_nemu_golden_initialize_testtop",
                      &impl_->initialize_testtop_, error))) {
      close();
      return false;
    }
  }
  return true;
}

bool NemuGoldenModel::initialize(const GoldenMemoryCallbacks& callbacks,
                                std::string* error, GoldenMode mode) {
  if (!is_open()) {
    set_error(error, "NEMU golden provider is not open");
    return false;
  }
  if (impl_->initialized_) {
    set_error(error, "NEMU golden provider is already initialized");
    return false;
  }
  if (!callbacks.read || !callbacks.write) {
    set_error(error, "NEMU golden memory read and write callbacks are required");
    return false;
  }

  std::lock_guard<std::mutex> lock(active_model_mutex);
  if (active_model != nullptr && active_model != this) {
    set_error(error,
              "another NEMU golden model is already initialized in this process");
    return false;
  }

  impl_->callbacks_ = callbacks;
  impl_->callback_error_.clear();
  cute_nemu_golden_memory_callbacks_t provider_callbacks = {};
  provider_callbacks.struct_size = sizeof(provider_callbacks);
  provider_callbacks.abi_version = CUTE_NEMU_GOLDEN_ABI_VERSION;
  provider_callbacks.opaque = impl_;
  provider_callbacks.read = &Impl::read_memory;
  provider_callbacks.write = &Impl::write_memory;
  const bool testtop = mode != GoldenMode::kSemantic && impl_->initialize_testtop_;
  const auto provider_init = testtop ? impl_->initialize_testtop_ : impl_->initialize_;
  const int32_t status = provider_init(&provider_callbacks);
  if (!impl_->finish_call(status, "NEMU golden initialization", error)) {
    impl_->callbacks_ = GoldenMemoryCallbacks{};
    return false;
  }
  impl_->initialized_ = true;
  impl_->mode_ = mode;
  active_model = this;
  return true;
}

bool NemuGoldenModel::reset(std::string* error) {
  if (!is_initialized()) {
    set_error(error, "NEMU golden provider is not initialized");
    return false;
  }
  impl_->callback_error_.clear();
  return impl_->finish_call(impl_->reset_(), "NEMU golden reset", error);
}

bool NemuGoldenModel::execute(const SequenceOperation& operation,
                              size_t operation_index, std::string* error) {
  if (!is_initialized()) {
    set_error(error, "NEMU golden provider is not initialized");
    return false;
  }

  const std::string prefix = operation_prefix(operation, operation_index);
  if (!validate_operation(operation, impl_->capabilities_, impl_->mode_, prefix, error)) return false;
  impl_->callback_error_.clear();
  int32_t status = 0;
  switch (operation.kind) {
    case SequenceOperationKind::kLsu: {
      cute_nemu_golden_lsu_operation_t value = {};
      value.struct_size = sizeof(value);
      value.address = operation.lsu.address;
      value.stride = operation.lsu.stride;
      value.rows = operation.lsu.rows;
      value.columns = operation.lsu.columns;
      value.store = operation.lsu.store;
      value.transpose = operation.lsu.transpose;
      value.matrix = operation.lsu.matrix;
      value.element_width = operation.lsu.element_width;
      switch (operation.lsu.target) {
        case LsuOperation::Target::kA:
          value.target = CUTE_NEMU_GOLDEN_TARGET_A;
          break;
        case LsuOperation::Target::kB:
          value.target = CUTE_NEMU_GOLDEN_TARGET_B;
          break;
        case LsuOperation::Target::kAcc:
          value.target = CUTE_NEMU_GOLDEN_TARGET_ACC;
          break;
      }
      status = impl_->execute_lsu_(&value);
      break;
    }
    case SequenceOperationKind::kMma: {
      cute_nemu_golden_mma_operation_t value = {};
      value.struct_size = sizeof(value);
      value.m = operation.mma.m;
      value.n = operation.mma.n;
      value.k = operation.mma.k;
      value.source_a = operation.mma.source_a;
      value.source_b = operation.mma.source_b;
      value.destination = operation.mma.destination;
      value.source_a_type = operation.mma.source_a_type;
      value.source_b_type = operation.mma.source_b_type;
      value.destination_type = operation.mma.destination_type;
      value.is_fp = operation.mma.is_fp;
      value.saturate = operation.mma.saturate;
      value.rounding_mode = operation.mma.rounding_mode;
      status = operation.mma.block_scaled ? impl_->execute_scaled_mma_(&value)
                                          : impl_->execute_mma_(&value);
      break;
    }
    case SequenceOperationKind::kMzero: {
      cute_nemu_golden_mzero_operation_t value = {};
      value.struct_size = sizeof(value);
      value.matrix = operation.mzero.matrix;
      status = impl_->execute_mzero_(&value);
      break;
    }
    case SequenceOperationKind::kRelease: {
      cute_nemu_golden_release_operation_t value = {};
      value.struct_size = sizeof(value);
      value.sync_read = operation.release.sync_read;
      status = impl_->execute_release_(&value);
      break;
    }
    case SequenceOperationKind::kRawAmuCtrl:
      if (operation.raw_command.op == 3) {
        constexpr uint32_t kMzeroOpType = 0x1b8;
        const uint32_t low_word = operation.raw_command.data[0];
        // TaskController.isMzeroLike decodes opType[8:2].
        if ((low_word & 0x1fcu) != kMzeroOpType) return true;

        cute_nemu_golden_mzero_operation_t value = {};
        value.struct_size = sizeof(value);
        value.matrix = static_cast<uint8_t>((low_word >> 9) & 0xfu);
        status = impl_->execute_mzero_(&value);
        break;
      }
      set_error(error, prefix +
                           " is not supported by the semantic golden model");
      return false;
  }
  return impl_->finish_call(status, prefix, error);
}

void NemuGoldenModel::close() {
  std::lock_guard<std::mutex> lock(active_model_mutex);
  if (impl_->initialized_ && impl_->destroy_ != nullptr) impl_->destroy_();
  if (active_model == this) active_model = nullptr;
  impl_->initialized_ = false;
  impl_->callbacks_ = GoldenMemoryCallbacks{};
  impl_->callback_error_.clear();
  if (impl_->library_ != nullptr) dlclose(impl_->library_);
  impl_->library_ = nullptr;
  impl_->clear_symbols();
}

bool NemuGoldenModel::is_open() const { return impl_->library_ != nullptr; }

bool NemuGoldenModel::is_initialized() const {
  return impl_->initialized_;
}

bool NemuGoldenModel::uses_testtop_geometry() const {
  return impl_->mode_ != GoldenMode::kSemantic && impl_->initialize_testtop_ != nullptr;
}

}  // namespace verification
}  // namespace cute
