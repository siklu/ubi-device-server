// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace ubi_device_protocol {

/**
 * @brief Builds the arguments of a request to ubi-device-server. The format is
 * described in UbiDeviceProtocol.h
 *
 */
class ArgumentWriter {
 public:
  ArgumentWriter& AddString(std::string_view value);
  ArgumentWriter& AddBool(bool value);
  ArgumentWriter& AddInt64(int64_t value);

  [[nodiscard]] const std::string& GetArguments() const { return arguments_; }

 private:
  template <class T>
  void AddInteger(T value);

  std::string arguments_;
};

}  // namespace ubi_device_protocol
