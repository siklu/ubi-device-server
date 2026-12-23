// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <gmock/gmock.h>

#include "IMtdTable.h"

struct MockIMtdTable : public ubi_device_server::IMtdTable {
  MOCK_METHOD(Result, GetMtdNum, (const std::string&), (const override));
};
