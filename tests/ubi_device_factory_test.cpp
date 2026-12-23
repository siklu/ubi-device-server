// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string_view>

#include "MockIMtdTable.h"
#include "UbiDevice.h"
#include "UbiDeviceFactory.h"

using testing::_;
using testing::InSequence;
using testing::Return;
using ubi_device_server::IMtdTable;
using ubi_device_server::MakeUnexpected;
using ubi_device_server::UbiDevice;
using ubi_device_server::UbiDeviceFactory;
using ubi_device_server::Unit;

namespace {
struct MockUbiDeviceForFactoryTest : UbiDevice {
  using UbiDevice::UbiDevice;

  MOCK_METHOD(Result, Init, (bool), (override));
};

struct MockUbiDeviceFactory : UbiDeviceFactory {
  using UbiDeviceFactory::UbiDeviceFactory;

  MOCK_METHOD(std::shared_ptr<UbiDevice>, CreateUbiDeviceInstance,
              (const IMtdTable::MtdNum), (override));
};

struct UbiDeviceFactoryTest : testing::Test {
  const std::string dummy_mtd_device_name{"test_mtd_device"};
  const MockIMtdTable::MtdNum dummy_mtd_num{3254672};

  std::shared_ptr<MockIMtdTable> mtd_table_;
  std::shared_ptr<MockUbiDeviceForFactoryTest> ubi_device_;
  std::shared_ptr<MockUbiDeviceFactory> ubi_device_factory_;

  void SetUp() override {
    mtd_table_ = std::make_shared<MockIMtdTable>();
    ON_CALL(*mtd_table_, GetMtdNum)
        .WillByDefault([this](std::string_view mtd_name) -> IMtdTable::Result {
          if (dummy_mtd_device_name == mtd_name) {
            return dummy_mtd_num;
          }

          return MakeUnexpected(
              IMtdTable::ErrorCode::kCreateMtdNameToNumNotFoundError);
        });
    EXPECT_CALL(*mtd_table_, GetMtdNum(_)).Times(0);

    ubi_device_ = std::make_shared<MockUbiDeviceForFactoryTest>(dummy_mtd_num);
    ON_CALL(*ubi_device_, Init).WillByDefault(Return(Unit{}));
    EXPECT_CALL(*ubi_device_, Init(_)).Times(0);

    ubi_device_factory_ = std::make_shared<MockUbiDeviceFactory>(mtd_table_);
    ON_CALL(*ubi_device_factory_, CreateUbiDeviceInstance)
        .WillByDefault(Return(ubi_device_));
    EXPECT_CALL(*ubi_device_factory_, CreateUbiDeviceInstance(_)).Times(0);
  }
};

}  // namespace

TEST_F(UbiDeviceFactoryTest, CreateUbiDevice_Success) {
  InSequence sequence;
  EXPECT_CALL(*mtd_table_, GetMtdNum(dummy_mtd_device_name)).Times(1);
  EXPECT_CALL(*ubi_device_factory_, CreateUbiDeviceInstance(dummy_mtd_num))
      .Times(1);
  constexpr auto is_to_format_first = false;
  EXPECT_CALL(*ubi_device_, Init(is_to_format_first)).Times(1);

  const auto maybe_ubi_device = ubi_device_factory_->CreateUbiDevice(
      dummy_mtd_device_name, is_to_format_first);

  ASSERT_FALSE(maybe_ubi_device.hasError());
  EXPECT_EQ(ubi_device_, maybe_ubi_device.value());
}

TEST_F(UbiDeviceFactoryTest, CreateUbiDevice_GetMtdNumFailed) {
  const std::string bad_mtd_device_name{"bad_mtd_device_name"};
  EXPECT_CALL(*mtd_table_, GetMtdNum(bad_mtd_device_name)).Times(1);

  constexpr auto is_to_format_first = false;
  const auto maybe_ubi_device = ubi_device_factory_->CreateUbiDevice(
      bad_mtd_device_name, is_to_format_first);

  ASSERT_TRUE(maybe_ubi_device.hasError());
  EXPECT_EQ(static_cast<int32_t>(
                IMtdTable::ErrorCode::kCreateMtdNameToNumNotFoundError),
            maybe_ubi_device.error());
}

TEST_F(UbiDeviceFactoryTest, CreateUbiDevice_InitFailed) {
  InSequence sequence;
  EXPECT_CALL(*mtd_table_, GetMtdNum(dummy_mtd_device_name)).Times(1);
  EXPECT_CALL(*ubi_device_factory_, CreateUbiDeviceInstance(dummy_mtd_num))
      .Times(1);
  constexpr auto is_to_format_first = true;
  constexpr int some_error_code = 3716;
  EXPECT_CALL(*ubi_device_, Init(is_to_format_first))
      .Times(1)
      .WillOnce(Return(MakeUnexpected(some_error_code)));

  const auto maybe_ubi_device = ubi_device_factory_->CreateUbiDevice(
      dummy_mtd_device_name, is_to_format_first);

  ASSERT_TRUE(maybe_ubi_device.hasError());
  EXPECT_EQ(some_error_code, maybe_ubi_device.error());
}
