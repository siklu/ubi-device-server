// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include "MtdTable.h"

#include <glog/logging.h>

#include <fstream>
#include <sstream>

namespace ubi_device_server {

const std::string kMtdDevicePrefixPath = "/sys/class/mtd/";

// constructor
MtdTable::MtdTable(MtdNameToNumTable&& mtd_name_to_num_table)
    : mtd_name_to_num_table_(std::move(mtd_name_to_num_table)) {}

// Create
MtdTable::MtdNameToNumTable MtdTable::GetMtdNameToNumTable() {
  MtdNameToNumTable mtd_name_to_num_table;

  MtdNum mtd_num = 0;

  while (true) {
    std::stringstream mtd_name_path;
    mtd_name_path << kMtdDevicePrefixPath << "mtd" << mtd_num << "/name";

    // open mtd name file
    std::ifstream mtd_name_file(mtd_name_path.str());
    if (!mtd_name_file) {
      break;
    }

    // read the mtd name
    std::string mtd_name;
    mtd_name_file >> mtd_name;
    mtd_name_file.close();

    // add key+value to unordered map
    mtd_name_to_num_table[mtd_name] = mtd_num;

    mtd_num++;
  };

  return mtd_name_to_num_table;
}

// GetMtdNum
MtdTable::Result MtdTable::GetMtdNum(const std::string& mtd_name) const {
  auto got = mtd_name_to_num_table_.find(mtd_name);

  if (got == mtd_name_to_num_table_.end()) {
    LOG(ERROR) << "Mtd name not found in mtd table. mtd_name=" << mtd_name;
    return MakeUnexpected(ErrorCode::kCreateMtdNameToNumNotFoundError);
  }

  return got->second;
}

}  // namespace ubi_device_server
