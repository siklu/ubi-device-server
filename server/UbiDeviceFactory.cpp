// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include "UbiDeviceFactory.h"

#include <glog/logging.h>

#include <utility>

#include "UbiDevice.h"

namespace ubi_device_server {

UbiDeviceFactory::UbiDeviceFactory(std::shared_ptr<IMtdTable> mtd_table)
    : mtd_table_{std::move(mtd_table)} {}

std::shared_ptr<UbiDevice> UbiDeviceFactory::CreateUbiDeviceInstance(
    const IMtdTable::MtdNum mtd_num) {
  return std::make_shared<UbiDevice>(mtd_num);
}

Result<std::shared_ptr<IUbiDeviceOps>, int32_t>
UbiDeviceFactory::CreateUbiDevice(const std::string& mtd_device_name,
                                  bool is_to_format_first) {
  const auto get_mtd_num_result = mtd_table_->GetMtdNum(mtd_device_name);
  if (get_mtd_num_result.hasError()) {
    LOG(ERROR) << "GetMtdNum failed! error code = "
               << static_cast<int32_t>(get_mtd_num_result.error())
               << " mtd_device_name " << mtd_device_name;
    return MakeUnexpected(static_cast<int32_t>(get_mtd_num_result.error()));
  }

  const auto mtd_num = get_mtd_num_result.value();

  auto ubi_device = CreateUbiDeviceInstance(mtd_num);

  if (const auto attach_result = ubi_device->Init(is_to_format_first);
      attach_result.hasError()) {
    LOG(ERROR) << "ubi_device_.Attach failed! "
               << " error=" << static_cast<int32_t>(attach_result.error());
    return MakeUnexpected(static_cast<int32_t>(attach_result.error()));
  }

  return std::shared_ptr<IUbiDeviceOps>(std::move(ubi_device));
}

}  // namespace ubi_device_server
