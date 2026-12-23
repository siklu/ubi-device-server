// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "UbiDeviceProtocol.h"
#include "UbiResult.h"

namespace ubi_device_server {

/**
 * @brief The UBI operations on one MTD device that the server does for its
 * client
 *
 * The errors are int32_t and not ErrorCode because they are what the server
 * sends back, and that can be a code of IMtdTable or kUnspecifiedError too.
 */
class IUbiDeviceOps {
 public:
  using ErrorCode = ubi_device_protocol::ErrorCode;
  using Result = ubi_device_server::Result<Unit, int32_t>;

  IUbiDeviceOps() = default;
  IUbiDeviceOps(const IUbiDeviceOps&) = delete;
  IUbiDeviceOps(IUbiDeviceOps&&) = delete;
  IUbiDeviceOps& operator=(const IUbiDeviceOps&) = delete;
  IUbiDeviceOps& operator=(IUbiDeviceOps&&) = delete;
  virtual ~IUbiDeviceOps();

  /**
   * @brief make ubi volume
   *
   * @param vol_name  - volume name (e.g rootfs)
   * @param size_in_bytes - size of volume. 0 means max available size
   * @return error code
   */
  virtual Result MakeVolume(const std::string& vol_name,
                            uint32_t size_in_bytes) = 0;

  /**
   * @brief remove UBI volume
   *
   * @param vol_name - UBI volume name
   * @param is_to_print_log_error - false when it is fine for the volume not to
   * exist, e.g. before MakeVolume
   * @return error code
   */
  virtual Result RemoveVolume(const std::string& vol_name,
                              bool is_to_print_log_error) = 0;

  /**
   * @brief write ubifs image to ubi volume
   *
   * @param vol_name - UBI volume name
   * @param ubifs_image_file_str - UBIFS image file name
   * @param skip_bytes - leading bytes to skip from input file
   * @param size - bytes to read from input. 0 means until the end of file
   * @return error code
   */
  virtual Result UpdateVolume(const std::string& vol_name,
                              const std::string& ubifs_image_file_str,
                              uint32_t skip_bytes, uint32_t size) = 0;

  /**
   * @brief mount a volume
   *
   * @param vol_name - volume name
   * @param dir_to_mount - dir to mount. e.g. /tmp/mnt
   * @return error code
   */
  virtual Result MountVolume(const std::string& vol_name,
                             const std::filesystem::path& dir_to_mount) = 0;

  /**
   * @brief unmount volume
   *
   * @param dir_to_unmount - the mount target dir
   * @return error code
   */
  virtual Result UnmountVolume(const std::filesystem::path& dir_to_unmount) = 0;

  virtual Result Format() = 0;

  virtual Result Attach() = 0;

  virtual Result Detach() = 0;
};

}  // namespace ubi_device_server
