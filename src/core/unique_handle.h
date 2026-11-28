#pragma once

#include <windows.h>

namespace qpk::core {

// Owned HANDLE wrapper: closes on destruction, never copies.
class UniqueHandle {
 public:
  UniqueHandle() = default;
  explicit UniqueHandle(HANDLE handle) : handle_(handle) {}
  ~UniqueHandle() { Close(); }

  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;
  UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.handle_) {
    other.handle_ = nullptr;
  }
  UniqueHandle& operator=(UniqueHandle&& other) noexcept {
    Close();
    handle_ = other.handle_;
    other.handle_ = nullptr;
    return *this;
  }

  void Close() {
    if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
    }
    handle_ = nullptr;
  }

  HANDLE Get() const { return handle_; }
  bool Valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
  explicit operator bool() const { return Valid(); }

 private:
  HANDLE handle_ = nullptr;
};

}  // namespace qpk::core
