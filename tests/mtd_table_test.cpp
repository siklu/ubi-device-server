// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <string>

#include "FlashTestConfig.h"
#include "MtdTable.h"

using ubi_device_server::MtdTable;

namespace {

const std::string kMtdNameJibrishStr = "asdfasdgasg";

/*-------------------
  FIXTURE Test class
-------------------*/

class MtdTableTest : public testing::Test {
 public:
  void SetUp() override { mtd_table_ = std::make_shared<MtdTable>(); }

  std::shared_ptr<MtdTable> mtd_table_;
};

}  // namespace

/*-------
  TESTS
--------*/

// GetMtdNum finds the partition of the flash tests, by the name in sysfs
TEST_F(MtdTableTest, GetMtdNum) {
  const auto mtd_name = flash_test::GetTestMtdName();
  if (!mtd_name.has_value()) {
    GTEST_SKIP() << flash_test::kSkipMessage;
  }
  const auto get_mtd_num_result = mtd_table_->GetMtdNum(*mtd_name);
  ASSERT_FALSE(get_mtd_num_result.hasError())
      << "GetMtdNum failed, error=" << int(get_mtd_num_result.error())
      << " name=" << *mtd_name;

  std::ifstream name_file("/sys/class/mtd/mtd" +
                          std::to_string(get_mtd_num_result.value()) + "/name");
  std::string name;
  std::getline(name_file, name);
  EXPECT_EQ(name, *mtd_name);
}

// test MtdTable GetMtdNum functionality (search) - negative
TEST_F(MtdTableTest, GetMtdNumNegative) {
  auto get_mtd_num_result = mtd_table_->GetMtdNum(kMtdNameJibrishStr);
  ASSERT_TRUE(get_mtd_num_result.hasError())
      << "ubi_device_.GetMtdNum did not fail! mtd_name=" << kMtdNameJibrishStr
      << " error=" << int(get_mtd_num_result.error());
  EXPECT_EQ(get_mtd_num_result.error(),
            ubi_device_server::IMtdTable::ErrorCode::
                kCreateMtdNameToNumNotFoundError);
}
