#include "cute_verification/nemu_ctrl_model.h"

#include <dlfcn.h>

#include <utility>

namespace cute {
namespace verification {

namespace {

enum { kDifftestToRef = 1 };
enum { kDifftestToDut = 0 };

NemuCtrlModel::AmuCallback* g_active_callback = nullptr;
void* g_active_owner = nullptr;

extern "C" void cute_nemu_ctrl_amu_trampoline(NemuCtrlEvent event) {
  if (g_active_callback == nullptr || !*g_active_callback) return;
  (*g_active_callback)(event);
}

template <typename Fn>
bool resolve_symbol(void* handle, const char* name, Fn* fn,
                    std::string* error) {
  dlerror();
  void* symbol = dlsym(handle, name);
  const char* lookup_error = dlerror();
  if (lookup_error != nullptr || symbol == nullptr) {
    if (error != nullptr) {
      *error = std::string("dlsym(") + name + ") failed: " +
               (lookup_error != nullptr ? lookup_error : "null");
    }
    return false;
  }
  *fn = reinterpret_cast<Fn>(symbol);
  return true;
}

}  // namespace

class NemuCtrlModel::Impl {
 public:
  void* handle = nullptr;
  void (*ctrl_init)() = nullptr;
  void (*ctrl_memcpy_init)(uint64_t, void*, size_t, bool) = nullptr;
  void (*ctrl_exec)() = nullptr;
  int (*ctrl_status)() = nullptr;
  void (*ctrl_register_amu_callback)(void (*)(NemuCtrlEvent)) = nullptr;
  void (*ctrl_msync_advance)(uint8_t) = nullptr;
  AmuCallback callback;
  bool initialized = false;

  void clear() {
    ctrl_init = nullptr;
    ctrl_memcpy_init = nullptr;
    ctrl_exec = nullptr;
    ctrl_status = nullptr;
    ctrl_register_amu_callback = nullptr;
    ctrl_msync_advance = nullptr;
    callback = nullptr;
    initialized = false;
  }
};

NemuCtrlModel::NemuCtrlModel() : impl_(new Impl) {}

NemuCtrlModel::~NemuCtrlModel() {
  close();
  delete impl_;
}

bool NemuCtrlModel::open(const std::string& library_path, std::string* error) {
  close();
  void* handle = dlopen(library_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle == nullptr) {
    if (error != nullptr) {
      *error = std::string("dlopen failed: ") + dlerror();
    }
    return false;
  }

  if (!resolve_symbol(handle, "ctrl_init", &impl_->ctrl_init, error) ||
      !resolve_symbol(handle, "ctrl_memcpy_init", &impl_->ctrl_memcpy_init,
                      error) ||
      !resolve_symbol(handle, "ctrl_exec", &impl_->ctrl_exec, error) ||
      !resolve_symbol(handle, "ctrl_status", &impl_->ctrl_status, error) ||
      !resolve_symbol(handle, "ctrl_register_amu_callback",
                      &impl_->ctrl_register_amu_callback, error) ||
      !resolve_symbol(handle, "ctrl_msync_advance", &impl_->ctrl_msync_advance,
                      error)) {
    dlclose(handle);
    impl_->clear();
    return false;
  }

  impl_->handle = handle;
  return true;
}

bool NemuCtrlModel::initialize(std::string* error) {
  if (!is_open()) {
    if (error != nullptr) *error = "NEMU ctrl library is not open";
    return false;
  }
  if (g_active_owner != nullptr && g_active_owner != impl_) {
    if (error != nullptr) {
      *error = "another NemuCtrlModel is already active in this process";
    }
    return false;
  }
  impl_->ctrl_init();
  g_active_owner = impl_;
  g_active_callback = &impl_->callback;
  impl_->initialized = true;
  return true;
}

bool NemuCtrlModel::register_amu_callback(AmuCallback callback,
                                          std::string* error) {
  if (!is_initialized()) {
    if (error != nullptr) *error = "NEMU ctrl model is not initialized";
    return false;
  }
  impl_->callback = std::move(callback);
  impl_->ctrl_register_amu_callback(&cute_nemu_ctrl_amu_trampoline);
  return true;
}

bool NemuCtrlModel::load_image(uint64_t address,
                               const std::vector<uint8_t>& bytes,
                               std::string* error) {
  if (!is_initialized()) {
    if (error != nullptr) *error = "NEMU ctrl model is not initialized";
    return false;
  }
  if (bytes.empty()) {
    if (error != nullptr) *error = "workload image is empty";
    return false;
  }
  impl_->ctrl_memcpy_init(address, const_cast<uint8_t*>(bytes.data()),
                          bytes.size(), kDifftestToRef);
  return true;
}

bool NemuCtrlModel::read_memory(uint64_t address, size_t size,
                                std::vector<uint8_t>* bytes,
                                std::string* error) {
  if (!is_initialized()) {
    if (error != nullptr) *error = "NEMU ctrl model is not initialized";
    return false;
  }
  if (bytes == nullptr) {
    if (error != nullptr) *error = "NEMU memory output is null";
    return false;
  }
  bytes->resize(size);
  if (size != 0) {
    impl_->ctrl_memcpy_init(address, bytes->data(), size, kDifftestToDut);
  }
  return true;
}

bool NemuCtrlModel::exec(std::string* error) {
  if (!is_initialized()) {
    if (error != nullptr) *error = "NEMU ctrl model is not initialized";
    return false;
  }
  impl_->ctrl_exec();
  return true;
}

int NemuCtrlModel::status() const {
  if (!is_initialized() || impl_->ctrl_status == nullptr) return 1;
  return impl_->ctrl_status();
}

bool NemuCtrlModel::msync_advance(uint8_t sync_idx, std::string* error) {
  if (!is_initialized()) {
    if (error != nullptr) *error = "NEMU ctrl model is not initialized";
    return false;
  }
  impl_->ctrl_msync_advance(sync_idx);
  return true;
}

void NemuCtrlModel::close() {
  if (g_active_owner == impl_) {
    g_active_owner = nullptr;
    g_active_callback = nullptr;
  }
  if (impl_->handle != nullptr) {
    dlclose(impl_->handle);
    impl_->handle = nullptr;
  }
  impl_->clear();
}

bool NemuCtrlModel::is_open() const { return impl_->handle != nullptr; }

bool NemuCtrlModel::is_initialized() const {
  return impl_->initialized && is_open();
}

}  // namespace verification
}  // namespace cute
