// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <gmock/gmock.h>

#include <memory>
#include <string>

#include "IUbiDeviceOps.h"
#include "IUbiDeviceOpsFactory.h"

class UbiDeviceOpsMock : public ubi_device_server::IUbiDeviceOps {
 public:
  MOCK_METHOD(Result, MakeVolume,
              (const std::string& vol_name, uint32_t size_in_bytes),
              (override));
  MOCK_METHOD(Result, RemoveVolume,
              (const std::string& vol_name, bool is_to_print_log_error),
              (override));
  MOCK_METHOD(Result, UpdateVolume,
              (const std::string& vol_name,
               const std::string& ubifs_image_file_str, uint32_t skip_bytes,
               uint32_t size),
              (override));
  MOCK_METHOD(Result, MountVolume,
              (const std::string& vol_name,
               const std::filesystem::path& dir_to_mount),
              (override));
  MOCK_METHOD(Result, UnmountVolume,
              (const std::filesystem::path& dir_to_unmount), (override));
  MOCK_METHOD(Result, Format, (), (override));
  MOCK_METHOD(Result, Attach, (), (override));
  MOCK_METHOD(Result, Detach, (), (override));
};

class UbiDeviceOpsFactoryMock : public ubi_device_server::IUbiDeviceOpsFactory {
 public:
  using CreateResult = ubi_device_server::Result<
      std::shared_ptr<ubi_device_server::IUbiDeviceOps>, int32_t>;

  MOCK_METHOD(CreateResult, CreateUbiDevice,
              (const std::string& mtd_device_name, bool is_to_format_first),
              (override));
};
