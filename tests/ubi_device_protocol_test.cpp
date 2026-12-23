// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "RunTest.h"
#include "UbiDeviceProtocol.h"

using ubi_device_protocol::DecodeRequestHeader;
using ubi_device_protocol::DecodeResponse;
using ubi_device_protocol::EncodeRequestHeader;
using ubi_device_protocol::EncodeResponse;
using ubi_device_protocol::RequestHeader;
using ubi_device_protocol::Response;

namespace {

// The devices are little-endian, and both ends run on the same one
constexpr std::string_view kHeaderBytes{
    "UBI1"
    "\x05\x00\x00\x00"
    "\x04\x03\x02\x01",
    12};
constexpr std::string_view kResponseBytes{
    "\x01\x00\x00\x00"
    "\xfc\xff\xff\xff",
    8};
constexpr uint32_t kCommand = 5;
constexpr uint32_t kArgumentsSize = 0x01020304;
constexpr int32_t kErrorCode = -4;

}  // namespace

TEST(UbiDeviceProtocolTest, RequestHeader__bytes) {
  RunTest(
      "EncodeRequestHeader writes magic, command and arguments_size in this "
      "order, in host byte order, and DecodeRequestHeader reads them back",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        const RequestHeader header{ubi_device_protocol::kRequestMagic, kCommand,
                                   kArgumentsSize};
        EXPECT_EQ(EncodeRequestHeader(header), kHeaderBytes);

        const auto decoded = DecodeRequestHeader(kHeaderBytes);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded->magic, ubi_device_protocol::kRequestMagic);
        EXPECT_EQ(decoded->command, kCommand);
        EXPECT_EQ(decoded->arguments_size, kArgumentsSize);
      });
}

TEST(UbiDeviceProtocolTest, Response__bytes) {
  RunTest(
      "EncodeResponse writes is_error, then error_code, in host byte order, "
      "and DecodeResponse reads them back",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        EXPECT_EQ(EncodeResponse(Response{1, kErrorCode}), kResponseBytes);

        const auto decoded = DecodeResponse(kResponseBytes);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded->is_error, 1U);
        EXPECT_EQ(decoded->error_code, kErrorCode);
      });
}

TEST(UbiDeviceProtocolTest, Decode__wrong_size) {
  RunTest(
      "DecodeRequestHeader and DecodeResponse return nothing for bytes that "
      "are shorter or longer than the struct",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        const std::string longer_header = std::string(kHeaderBytes) + "x";
        EXPECT_FALSE(DecodeRequestHeader(kHeaderBytes.substr(1)).has_value());
        EXPECT_FALSE(DecodeRequestHeader(longer_header).has_value());

        const std::string longer_response = std::string(kResponseBytes) + "x";
        EXPECT_FALSE(DecodeResponse(kResponseBytes.substr(1)).has_value());
        EXPECT_FALSE(DecodeResponse(longer_response).has_value());
        EXPECT_FALSE(DecodeResponse("").has_value());
      });
}
