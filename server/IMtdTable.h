// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstdint>
#include <string>

#include "UbiDeviceProtocol.h"
#include "UbiResult.h"

namespace ubi_device_server {

/**
 * @brief Interface that map mtd names to mtd number
 *
 */
struct IMtdTable {
  // The codes of the protocol, so that the server sends them as they are
  using ErrorCode = ubi_device_protocol::ErrorCode;

  using MtdNum = int32_t;

  using Result = ubi_device_server::Result<MtdNum, ErrorCode>;

  virtual ~IMtdTable();

  /**
   * @brief search the mtd_name_to_num_table_ and get the mtd num value
   *
   * @param mtd_name - mtd_name string
   * @return mtd_num or error code
   */
  virtual Result GetMtdNum(const std::string& mtd_name) const = 0;
};

}  // namespace ubi_device_server
