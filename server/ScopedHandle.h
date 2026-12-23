// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <unistd.h>

#include <cstdint>
#include <utility>

namespace ubi_device_server {

/**
 * @brief Owns a handle and closes it at the end of the scope
 *
 * @tparam T type of the handle
 * @tparam closer function that closes it
 */
template <class T, auto closer>
class ScopedHandle {
 public:
  explicit ScopedHandle(T value) : value_(value) {}

  ScopedHandle(ScopedHandle&& other) noexcept
      : value_(other.value_),
        is_owner_(std::exchange(other.is_owner_, false)) {}
  ScopedHandle(const ScopedHandle&) = delete;

  // Not needed so far. A move assignment would have to close the old handle.
  ScopedHandle& operator=(ScopedHandle&& other) = delete;
  ScopedHandle& operator=(const ScopedHandle&) = delete;

  ~ScopedHandle() {
    if (is_owner_) {
      closer(value_);
    }
  }

  // The handle stays owned by this object
  [[nodiscard]] const T& GetValue() const { return value_; }

 private:
  T value_;
  // False in an object that was moved from
  bool is_owner_ = true;
};

using FileDescriptor = ScopedHandle<int32_t, &close>;

}  // namespace ubi_device_server
