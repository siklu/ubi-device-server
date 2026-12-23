// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "IUbiDeviceOps.h"
#include "UbiResult.h"

namespace ubi_device_server {

class IUbiDeviceOpsFactory {
 public:
  IUbiDeviceOpsFactory() = default;
  IUbiDeviceOpsFactory(const IUbiDeviceOpsFactory&) = delete;
  IUbiDeviceOpsFactory(IUbiDeviceOpsFactory&&) = delete;
  IUbiDeviceOpsFactory& operator=(const IUbiDeviceOpsFactory&) = delete;
  IUbiDeviceOpsFactory& operator=(IUbiDeviceOpsFactory&&) = delete;
  virtual ~IUbiDeviceOpsFactory();

  virtual Result<std::shared_ptr<IUbiDeviceOps>, int32_t> CreateUbiDevice(
      const std::string& mtd_device_name, bool is_to_format_first) = 0;
};

}  // namespace ubi_device_server
