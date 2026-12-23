// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#include "UbiDeviceProtocol.h"

#include <cstring>
#include <type_traits>

namespace ubi_device_protocol {

namespace {

template <class T>
std::string Encode(const T& value) {
  static_assert(std::is_trivially_copyable_v<T>, "T is not plain bytes");
  std::string bytes(sizeof(T), '\0');
  std::memcpy(bytes.data(), &value, sizeof(T));
  return bytes;
}

template <class T>
std::optional<T> Decode(std::string_view bytes) {
  static_assert(std::is_trivially_copyable_v<T>, "T is not plain bytes");
  if (bytes.size() != sizeof(T)) {
    return std::nullopt;
  }
  T value{};
  std::memcpy(&value, bytes.data(), sizeof(T));
  return value;
}

}  // namespace

std::string EncodeRequestHeader(const RequestHeader& header) {
  return Encode(header);
}

std::optional<RequestHeader> DecodeRequestHeader(std::string_view bytes) {
  return Decode<RequestHeader>(bytes);
}

std::string EncodeResponse(const Response& response) {
  return Encode(response);
}

std::optional<Response> DecodeResponse(std::string_view bytes) {
  return Decode<Response>(bytes);
}

}  // namespace ubi_device_protocol
