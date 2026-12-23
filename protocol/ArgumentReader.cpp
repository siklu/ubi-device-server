// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#include "ArgumentReader.h"

#include <cstring>
#include <utility>

namespace ubi_device_protocol {

ArgumentReader::ArgumentReader(std::string arguments)
    : arguments_(std::move(arguments)) {}

template <class T>
std::optional<T> ArgumentReader::ReadInteger() {
  T value{};
  if (arguments_.size() - position_ < sizeof(value)) {
    return std::nullopt;
  }
  std::memcpy(&value, &arguments_[position_], sizeof(value));
  position_ += sizeof(value);
  return value;
}

std::optional<std::string> ArgumentReader::ReadString() {
  const auto size = ReadInteger<uint32_t>();
  if (!size.has_value() || arguments_.size() - position_ < *size) {
    return std::nullopt;
  }
  auto value = arguments_.substr(position_, *size);
  position_ += *size;
  return value;
}

std::optional<bool> ArgumentReader::ReadBool() {
  const auto value = ReadInteger<uint8_t>();
  if (!value.has_value() || *value > 1) {
    return std::nullopt;
  }
  return *value == 1;
}

std::optional<int64_t> ArgumentReader::ReadInt64() {
  return ReadInteger<int64_t>();
}

bool ArgumentReader::IsAtEnd() const { return position_ == arguments_.size(); }

}  // namespace ubi_device_protocol
