// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstdlib>
#include <optional>
#include <string>

namespace flash_test {

/**
 * The flash tests attach, format and write the MTD partition that the
 * environment variable names, so they run only when it is set, on a device
 * where that partition may be erased.
 */
constexpr const char* kTestMtdVariable = "UBI_FLASH_TEST_MTD";

constexpr const char* kSkipMessage =
    "set UBI_FLASH_TEST_MTD to the name of an MTD partition that the test may "
    "erase";

/**
 * @return the name of the MTD partition of the flash tests, nothing if it is
 * not set
 */
inline std::optional<std::string> GetTestMtdName() {
  const char* name = std::getenv(kTestMtdVariable);
  if (name == nullptr || *name == '\0') {
    return std::nullopt;
  }
  return std::string(name);
}

}  // namespace flash_test
