// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <string>
#include <unordered_map>

#include "IMtdTable.h"

namespace ubi_device_server {

/**
 * @brief class that map mtd names to mtd number
 *
 */
class MtdTable : public IMtdTable {
 public:
  typedef std::unordered_map<std::string, MtdNum> MtdNameToNumTable;

  /**
   * @brief - build mtd_name to mtd_num table and create MtdTable shared pointer
   * based on it
   *
   * @return std::shared_ptr<MtdTable> or error code
   */
  static MtdNameToNumTable GetMtdNameToNumTable();

  /**
   * @brief search the mtd_name_to_num_table_ and get the mtd num value
   *
   * @param mtd_name - mtd_name string
   * @return mtd_num or error code
   */
  Result GetMtdNum(const std::string& mtd_name) const override;

  /**
   * @brief Construct a new Mtd Table object
   *
   * @param mtd_name_to_num_table - table of type unordered map
   */
  explicit MtdTable(
      MtdNameToNumTable&& mtd_name_to_num_table = GetMtdNameToNumTable());

 private:
  MtdNameToNumTable mtd_name_to_num_table_;
};

}  // namespace ubi_device_server
