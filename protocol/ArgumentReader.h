// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace ubi_device_protocol {

/**
 * @brief Reads the arguments of a request one after another. The format is
 * described in UbiDeviceProtocol.h
 *
 * Every Read function returns nothing if the bytes left do not hold such an
 * argument.
 */
class ArgumentReader {
 public:
  explicit ArgumentReader(std::string arguments);

  std::optional<std::string> ReadString();
  std::optional<bool> ReadBool();
  std::optional<int64_t> ReadInt64();

  /**
   * @brief Tell whether all the bytes were read
   */
  [[nodiscard]] bool IsAtEnd() const;

 private:
  template <class T>
  std::optional<T> ReadInteger();

  std::string arguments_;
  size_t position_ = 0;
};

}  // namespace ubi_device_protocol
