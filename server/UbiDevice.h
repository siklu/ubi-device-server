// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 *
 * Based on ubi-utils of mtd-utils (git.infradead.org/mtd-utils.git), rewritten
 * in C++ from 2020 on:
 *   ubiformat.c - Copyright (C) 2008 Nokia Corporation,
 *     author Artem Bityutskiy, GPL-2.0-or-later
 *   ubiattach.c, ubidetach.c - Copyright (C) 2007 Nokia Corporation,
 *     author Artem Bityutskiy, GPL-2.0-only
 *   ubimkvol.c, ubirmvol.c, ubiupdatevol.c - Copyright (c) International
 *     Business Machines Corp., 2006, authors Artem Bityutskiy, Frank Haverkamp,
 *     Joshua W. Boyer, GPL-2.0-or-later
 */

#pragma once

#include <inttypes.h>  // libmtd.h uses the types but does not include it
#include <libmtd.h>
#include <libubi.h>

#include <cstdint>
#include <filesystem>
#include <string>

#include "IMtdTable.h"
#include "IUbiDeviceOps.h"
#include "ScopedHandle.h"
#include "UbiResult.h"

// From libscan.h and libubigen.h of mtd-utils
struct ubi_scan_info;
struct ubigen_info;

namespace ubi_device_server {

/**
 * @brief A C++ wrapper class for UBI lib operations
 *
 * MTD device can be attached/detach to/from an UBI device
 * When MTD device is attached to an UBI device, an UBI volume can be created
 * based on the attached MTD device (MakeVolume).
 * RemoveVolume() will remove the created volume.
 * Mtd is attached to UBI at the object creation and detached at destruction
 * In Create there is an option for doing UBI format before the object creation.
 *
 * The class code uses static libraries of mtd-util (e.g. libubi.a, libscan.a)
 * The code itself is strongly based on open source executables in mtd-utils:
 *
 * ubiformat.c for Format
 * ubiattach.c for Attach
 * ubidetach.c for Detach
 * ubimkvol.c for MakeVolume
 * ubirmvol.c for RemoveVolume
 *
 * The motivation was not to call those executables directly (via system OS
 * call)
 *
 */

class UbiDevice : public IUbiDeviceOps {
 public:
  // TBD - instead taking this constants from here - take it from the building
  // ubifs image source (currently they are duplicated)
  static constexpr int kUbifsMinimumIOUnitSize = 4096;
  static constexpr int kUbifsLogicalEraseBlockSize = 253952;
  static constexpr int kUbifsMaximumLogicalEraseBlockCount = 924;

  /*
   * constructor
   * @param: mtd_num  - mtd number
   * note: the constructor is private - create object of this class only with
   * Create()
   */
  explicit UbiDevice(IMtdTable::MtdNum mtd_num);

  /**
   * @brief Destroy the Ubi Wrapper object
   *
   */
  ~UbiDevice() override;

  // disallow copy constructor
  UbiDevice(const UbiDevice&) = delete;

  // disallow assignment operator
  UbiDevice& operator=(const UbiDevice&) = delete;

  virtual Result Init(bool is_to_format_first);

  /**
   * @brief make ubi volume
   *
   * @param vol_name  - volume name (e.g rootfs)
   * @param size_in_bytes - size of valume. 0 means max available size
   * @return error code
   */
  Result MakeVolume(const std::string& vol_name,
                    uint32_t size_in_bytes = 0) override;
  /**
   * @brief remove UBI volume
   *
   * @param vol_name - UBI volume name
   * @param is_to_print_log_error - is to print error log in case of failures
   * explantion: sometimes the call to  RemoveVolume is only to clean possible
   * existing volume before calling MakeVolume. in this case it is ok to fail
   * and there is need to print error to the log
   * @return error code
   */
  Result RemoveVolume(const std::string& vol_name,
                      bool is_to_print_log_error = true) override;

  /**
   * @brief - write ubifs image to ubi volume
   *
   * @param vol_name - UBI volume name
   * @param ubifs_image_file_str - UBIFS image file name
   * @param skip_bytes - leading bytes to skip from input file - default is 0
   * @param size - bytes to read from input. default 0 means until the end of
   * file
   * @return error code
   */
  Result UpdateVolume(const std::string& vol_name,
                      const std::string& ubifs_image_file_str,
                      uint32_t skip_bytes = 0, uint32_t size = 0) override;

  /**
   * @brief Get the Ubi Volume File by volume name
   *
   * @param vol_name - e.g, "rootfs"
   * @return volume file (e.g, /dev/ubi2_0) or error code
   */
  ubi_device_server::Result<std::string, ErrorCode> GetUbiVolumeFile(
      const std::string& vol_name) const;

  /**
   * @brief mount a volume
   *
   * @param vol_name - volume name
   * @param dir_to_mount - dir to nount. e.g. /tmp/mnt
   * @return error code
   */
  Result MountVolume(const std::string& vol_name,
                     const std::filesystem::path& dir_to_mount) override;

  /**
   * @brief unmount volume
   *
   * @param dir_to_unmount - the mount target dir
   * @return error code
   */
  Result UnmountVolume(const std::filesystem::path& dir_to_unmount) override;

  Result Format(void) override;

  /**
   * @brief Attach MTD device to the UBI device
   *
   * @return error code
   */
  Result Attach() override;

  /**
   * @brief Detach MTD device from the UBI device
   *
   * @return error code
   */
  Result Detach() override;

  /**
   * @brief structure with UBI format attributes
   *
   */
  struct FormatAttr {
    unsigned int override_ec = 0;
    int subpage_size = 0;
    int vid_hdr_offs = 0;
    int ubi_ver = 1;
    uint32_t image_seq = 0;
    long long ec = 0;
    int node_fd = 0;
  };

 private:
  using UbiLibHandle = ScopedHandle<libubi_t, &libubi_close>;

  // An UBI volume, and the libubi handle that found it
  struct UbiVolume {
    UbiLibHandle lib_ubi;
    ubi_vol_info info;
  };

  /**
   * @brief check that the mtd device is not already attached to a UBI device
   *
   * @param mtd_num
   * @return ubi_device_server::Result<Unit, ErrorCode>
   */
  static ubi_device_server::Result<Unit, ErrorCode> CheckIsNotAttachedToUbi(
      IMtdTable::MtdNum mtd_num);

  /**
   * @brief Fills and checks MTD information.
   * It calls inside CheckIsNotAttachedToUbi
   *
   * @param lib_mtd_fd
   * @param mtd_device_file_name - mtd device file name
   * @param mtd
   * @return ErrorCode
   */
  static ubi_device_server::Result<Unit, ErrorCode> GetMtdInfo(
      libmtd_t lib_mtd_fd, const std::string& mtd_device_file_name,
      mtd_dev_info& mtd);

  /**
   * @brief format the UBI volume. (as an optional preperation before the UBI
   * object creation - hence, this function is static)
   *
   * @param mtd_num - mtd number
   * @return error code
   */
  static ubi_device_server::Result<Unit, ErrorCode> Format(
      IMtdTable::MtdNum mtd_num);

  /**
   * @brief execute the UBI format (internal function which is called from
   * Format)
   *
   * @param libmtd - lib mtd file descriptor
   * @param mtd - mtd_info
   * @param ui - ubigen_info
   * @param si - ubi scan info
   * @param start_eb - start eraseblock
   * @param mtd_device_fd - mtd device file descriptor
   * @return error code
   */
  static ubi_device_server::Result<Unit, UbiDevice::ErrorCode> FormatExec(
      libmtd_t lib_mtd_fd, const struct mtd_dev_info* mtd,
      const struct ubigen_info* ui, struct ubi_scan_info* si, int start_eb,
      const struct FormatAttr& format_attr);

  /**
   * @brief - mark bad blocks (internal format operation)
   *
   * @param mtd - mtd_info
   * @param si - ubi scan info
   * @param eb - eraseblock
   * @return error code
   */
  static ubi_device_server::Result<Unit, UbiDevice::ErrorCode> MarkBadBlocks(
      const struct mtd_dev_info* mtd, struct ubi_scan_info* si, int eb,
      int mtd_device_fd);

  /**
   * @brief - check consecutive bad blocks - they must not exceed limit.
   * (internal format operation)
   *
   * @param eb - eradeblock
   * @return error code
   */
  static ubi_device_server::Result<Unit, UbiDevice::ErrorCode>
  ConsecutiveBadBlocksCheck(int eb);

  /**
   * @brief Open libubi for Attach and Detach, and check that the kernel is
   * fresh enough for them
   *
   * @return the libubi handle or error code
   */
  static ubi_device_server::Result<UbiLibHandle, ErrorCode>
  OpenLibUbiForAttachDetach();

  /**
   * @brief Find an UBI volume of the attached UBI device by its name
   *
   * @param vol_name - UBI volume name
   * @param is_to_print_log_error - false when it is fine for the volume not to
   * exist
   * @return the volume or error code
   */
  [[nodiscard]] ubi_device_server::Result<UbiVolume, ErrorCode> FindVolume(
      const std::string& vol_name, bool is_to_print_log_error) const;

  /**
   * @brief - test UBI node (whether the node is a UBI device or volume node)
   *
   * @param lib_ubi_fd - descriptor for UBI lib
   * @param ubi_device_file_name - file name of UBI device
   * @param is_to_print_log_error - is to print log error
   * @return error code
   */
  ubi_device_server::Result<Unit, ErrorCode> UbiProbeNode(
      libubi_t lib_ubi_fd, const std::string& ubi_device_file_name,
      bool is_to_print_log_error = true) const;

  /**
   * @brief - write data to UBI volume file
   *
   * @param fd - file descriptor to ubi volume device
   * @param buf - data buffer to write
   * @param size - size to write from beginning of buffer
   * @param ubi_volume_file_name - to ubi volume file name (needed for logging)
   * @return error code
   */
  ubi_device_server::Result<Unit, ErrorCode> UbiWrite(
      int32_t fd, const char* buf, ssize_t size,
      const std::string& ubi_volume_file_name) const;
  /**
   * @brief retries UBI operations that fail with EBUSY (errno=16), which
   * indicates that the previous operation (e.g, UnmountVolume() was not
   * completely finished)
   *
   * @tparam Operation
   * @param operation
   * @return int32_t
   */
  template <typename Operation>
  int32_t RetryOnEbusy(Operation&& operation) const;

  // true if the ubi device is attached to mtd
  bool is_attached_ = false;

  // mtd number
  IMtdTable::MtdNum mtd_num_;

  // ubi device file name (e.g. /dev/ubi0, /dev/ubi1 etc.)
  std::string ubi_device_file_name_;
};

}  // namespace ubi_device_server
