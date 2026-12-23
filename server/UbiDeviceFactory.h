// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <memory>
#include <string>

#include "IMtdTable.h"
#include "IUbiDeviceOpsFactory.h"

namespace ubi_device_server {

class UbiDevice;

class UbiDeviceFactory : public IUbiDeviceOpsFactory {
 public:
  explicit UbiDeviceFactory(std::shared_ptr<IMtdTable> mtd_table);

  Result<std::shared_ptr<IUbiDeviceOps>, int32_t> CreateUbiDevice(
      const std::string& mtd_device_name, bool is_to_format_first) override;

 private:
  virtual std::shared_ptr<UbiDevice> CreateUbiDeviceInstance(
      IMtdTable::MtdNum mtd_num);

  std::shared_ptr<IMtdTable> mtd_table_;
};

}  // namespace ubi_device_server
