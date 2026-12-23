// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include "ArgumentReader.h"
#include "ArgumentWriter.h"
#include "RunTest.h"

using ubi_device_protocol::ArgumentReader;
using ubi_device_protocol::ArgumentWriter;

TEST(UbiDeviceArgumentsTest, AllTypes__read_back_in_order) {
  std::string arguments;
  RunTest(
      "The arguments that ArgumentWriter wrote are read by ArgumentReader in "
      "the same order, with an empty string and a string with a null inside",
      [&] {
        arguments = ArgumentWriter()
                        .AddString("rootfs")
                        .AddString("")
                        .AddString(std::string("a\0b", 3))
                        .AddBool(true)
                        .AddBool(false)
                        .AddInt64(std::numeric_limits<int64_t>::max())
                        .AddInt64(-1)
                        .GetArguments();
      },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        ArgumentReader reader(arguments);
        EXPECT_EQ(reader.ReadString(), "rootfs");
        EXPECT_EQ(reader.ReadString(), "");
        EXPECT_EQ(reader.ReadString(), std::string("a\0b", 3));
        EXPECT_EQ(reader.ReadBool(), true);
        EXPECT_EQ(reader.ReadBool(), false);
        EXPECT_EQ(reader.ReadInt64(), std::numeric_limits<int64_t>::max());
        EXPECT_FALSE(reader.IsAtEnd());
        EXPECT_EQ(reader.ReadInt64(), -1);
        EXPECT_TRUE(reader.IsAtEnd());
      });
}

TEST(UbiDeviceArgumentsTest, WireFormat__bytes_as_in_the_protocol) {
  RunTest(
      "ArgumentWriter writes the bytes that UbiDeviceProtocol.h describes: "
      "length and bytes of a string, one byte of a bool, no padding",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        EXPECT_EQ(ArgumentWriter().AddString("ab").AddBool(true).GetArguments(),
                  std::string("\x02\x00\x00\x00"
                              "ab"
                              "\x01",
                              7));
      });
}

TEST(UbiDeviceArgumentsTest, Truncated__nothing_is_read) {
  RunTest(
      "Every Read function returns nothing when the bytes end too early",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        EXPECT_EQ(ArgumentReader("").ReadString(), std::nullopt);
        EXPECT_EQ(ArgumentReader("").ReadBool(), std::nullopt);
        EXPECT_EQ(ArgumentReader("").ReadInt64(), std::nullopt);
        // The length itself is cut
        EXPECT_EQ(ArgumentReader(std::string(3, '\0')).ReadString(),
                  std::nullopt);
        EXPECT_EQ(ArgumentReader(std::string(7, '\0')).ReadInt64(),
                  std::nullopt);
        // The string is one byte shorter than its length
        const auto arguments =
            ArgumentWriter().AddString("rootfs").GetArguments();
        EXPECT_EQ(ArgumentReader(arguments.substr(0, arguments.size() - 1))
                      .ReadString(),
                  std::nullopt);
      });
}

TEST(UbiDeviceArgumentsTest, HugeStringLength__nothing_is_read) {
  RunTest(
      "ReadString returns nothing when the length is the largest uint32_t, "
      "and does not read past the end",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        EXPECT_EQ(ArgumentReader("\xff\xff\xff\xff"
                                 "abc")
                      .ReadString(),
                  std::nullopt);
      });
}

TEST(UbiDeviceArgumentsTest, BadBool__nothing_is_read) {
  RunTest(
      "ReadBool returns nothing for a byte other than 0 and 1",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] { EXPECT_EQ(ArgumentReader("\x02").ReadBool(), std::nullopt); });
}
