// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#include "ArgumentWriter.h"

#include <array>
#include <cstring>

namespace ubi_device_protocol {

template <class T>
void ArgumentWriter::AddInteger(T value) {
  std::array<char, sizeof(T)> bytes{};
  std::memcpy(bytes.data(), &value, sizeof(T));
  arguments_.append(bytes.data(), bytes.size());
}

ArgumentWriter& ArgumentWriter::AddString(std::string_view value) {
  AddInteger(static_cast<uint32_t>(value.size()));
  arguments_.append(value);
  return *this;
}

ArgumentWriter& ArgumentWriter::AddBool(bool value) {
  AddInteger(static_cast<uint8_t>(value ? 1 : 0));
  return *this;
}

ArgumentWriter& ArgumentWriter::AddInt64(int64_t value) {
  AddInteger(value);
  return *this;
}

}  // namespace ubi_device_protocol
