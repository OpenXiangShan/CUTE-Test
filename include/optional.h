#pragma once

namespace cute {
namespace verification {

// The VCS host compiler is limited to C++11. This covers the small optional
// surface used by the simulator-neutral sequence model without imposing a
// newer standard on the DPI build.
template <typename T>
class Optional {
 public:
  Optional() = default;
  Optional(const T& value) : has_value_(true), value_(value) {}

  Optional& operator=(const T& value) {
    value_ = value;
    has_value_ = true;
    return *this;
  }

  bool has_value() const { return has_value_; }
  operator bool() const { return has_value_; }
  T& operator*() { return value_; }
  const T& operator*() const { return value_; }
  T* operator->() { return &value_; }
  const T* operator->() const { return &value_; }

 private:
  bool has_value_ = false;
  T value_{};
};

}  // namespace verification
}  // namespace cute
