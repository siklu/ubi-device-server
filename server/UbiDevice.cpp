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

#include "UbiDevice.h"

#include <fcntl.h>
#include <glog/logging.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string_view>
#include <thread>

#define PROGRAM_NAME "mtd-utils"  // used by the mtd-utils lib (must be defined)
#include <mtd/ubi-media.h>
/* without this define, clang-format will reorder
 *  the includes and cause errors since ubi-media
 * needs to be included first.
 * just keep it here to avoid it */
#define avoid_include_reordering
#include <MtdTable.h>
#include <common.h>
#include <libscan.h>
#include <libubigen.h>

#include <string>

#include "ScopedHandle.h"

namespace ubi_device_server {

constexpr uint32_t kRetryMaxAttempts = 3;
constexpr uint32_t kRetryDelayMs = 100;

template <class T>
struct MallocDeleter {
  void operator()(T* ptr) { free(ptr); }
};

template <class T>
using MallocUniquePtr = std::unique_ptr<T, MallocDeleter<T>>;

constexpr std::string_view kDefaultCtrlDev = "/dev/ubi_ctrl";
constexpr std::string_view kUbiDeviceFilePrefix = "/dev/ubi";
constexpr std::string_view kMtdDeviceFilePrefix = "/dev/mtd";

// attach request defaults
constexpr int32_t kAttachDefaultDevNum = UBI_DEV_NUM_AUTO;
constexpr int32_t kAttachDefaultVidHdrOffset = 0;
constexpr int32_t kAttachDefaultMaxBebPer1024 = 0;

// make volume defaults
constexpr int32_t kMakeVolDefaultVolId = UBI_VOL_NUM_AUTO;
constexpr int32_t kMakeVolDefaultAlignment = 1;
constexpr int32_t kMakeVolDefaultVolType = UBI_DYNAMIC_VOLUME;

// format constants
constexpr int32_t kMaxConsecutiveBadBlocks = 4;

// Ubi scan info constants
constexpr auto kMinGoodBlocks = 2;
constexpr auto kPercentMax = 100;
constexpr auto kPercentile50 = 50;
constexpr auto kPercentile95 = 95;

using UbiLibFileHandle = ScopedHandle<libubi_t, &libubi_close>;
using MtdLibFileHandle = ScopedHandle<libmtd_t, &libmtd_close>;
using CStyleFileHandle = FileDescriptor;

using UbiScanInfo = ScopedHandle<ubi_scan_info*, &ubi_scan_free>;

static ubi_device_server::Result<UbiLibFileHandle, UbiDevice::ErrorCode>
CreateUbiLibFileHandle();

static ubi_device_server::Result<MtdLibFileHandle, UbiDevice::ErrorCode>
CreateMtdLibFileHandle();

static ubi_device_server::Result<UbiScanInfo, UbiDevice::ErrorCode>
GetUbiScanInfo(mtd_dev_info& mtd, UbiDevice::FormatAttr& format_attr) {
  ubi_scan_info* si = nullptr;

  // scan ubi
  if (auto ret = ubi_scan(&mtd, format_attr.node_fd, &si, 0 /*verbose*/);
      ret != 0) {
    LOG(ERROR) << "ubi_scan failed! failed to scan mtd" << mtd.mtd_num
               << " error code " << ret;
    return MakeUnexpected(UbiDevice::ErrorCode::kFormatUbiScanFailureError);
  }
  UbiScanInfo ubi_scan_info_raii(si);
  // erase blocks check
  if (si->good_cnt == 0) {
    LOG(ERROR) << "ubi_scan mtd" << mtd.mtd_num << " all " << si->bad_cnt
               << " eraseblocks are bad";
    return MakeUnexpected(
        UbiDevice::ErrorCode::kFormatBadEraseblocksAfterScanError);
  }

  if (si->good_cnt < kMinGoodBlocks) {
    LOG(ERROR) << "ubi_scan mtd" << mtd.mtd_num
               << " too few non-bad eraseblocks=" << si->good_cnt;
    return MakeUnexpected(
        UbiDevice::ErrorCode::kFormatTooFewNonBadEraseBlocksAfterScanError);
  }

  if (si->alien_cnt != 0) {
    LOG(WARNING) << si->alien_cnt << " of " << si->good_cnt
                 << " eraseblocks contain non-UBI data";
  }

  if (si->empty_cnt < si->good_cnt) {
    auto percent = (si->ok_cnt * kPercentMax) / si->good_cnt;
    /*
     * Make sure the majority of eraseblocks have valid
     * erase counters.
     */
    if (percent < kPercentile50) {
      LOG(WARNING) << "only " << si->ok_cnt << " of " << si->good_cnt
                   << " eraseblocks have valid erase counter. erase counter 0 "
                      "will be used for all eraseblocks";

      format_attr.ec = 0;
      format_attr.override_ec = 1;
    }
    if (percent < kPercentile95 && percent >= kPercentile50) {
      LOG(WARNING)
          << "only " << si->ok_cnt << " of " << si->good_cnt
          << " eraseblocks have valid erase counter. mean erase counter "
          << si->mean_ec << " will be used for the rest of eraseblock";
      format_attr.ec = si->mean_ec;
      format_attr.override_ec = 1;
    }
  }
  return ubi_scan_info_raii;
}

UbiDevice::UbiDevice(IMtdTable::MtdNum mtd_num) : mtd_num_(mtd_num) {}

UbiDevice::Result UbiDevice::Init(bool is_to_format_first) {
  // ensure that ubi is detached
  Detach();

  // format the UBI volume. (as an optional preperation before the UBI object
  // creation)
  if (is_to_format_first) {
    if (const auto get_format_result = Format(); get_format_result.hasError()) {
      return MakeUnexpected(static_cast<int32_t>(get_format_result.error()));
    }
  }

  auto attach_result = Attach();
  if (!attach_result.hasError()) {
    return Unit{};
  }

  if (static_cast<int32_t>(ErrorCode::kAttachCannotAttachMtdDevice) ==
          attach_result.error() &&
      !is_to_format_first) {
    LOG(WARNING) << "ubi_device_: Couldn't attach mtd device. Try to format it";
    if (const auto get_format_result = Format(); get_format_result.hasError()) {
      return MakeUnexpected(static_cast<int32_t>(get_format_result.error()));
    }
    LOG(WARNING) << "ubi_device_: mtd device was formatted successfully";

    attach_result = Attach();
    if (!attach_result.hasError()) {
      return Unit{};
    }
  }

  return MakeUnexpected(static_cast<int32_t>(attach_result.error()));
}

// OpenLibUbiForAttachDetach
ubi_device_server::Result<UbiDevice::UbiLibHandle, UbiDevice::ErrorCode>
UbiDevice::OpenLibUbiForAttachDetach() {
  auto get_ubi_lib_fd_result = CreateUbiLibFileHandle();
  if (get_ubi_lib_fd_result.hasError()) {
    LOG(ERROR) << "CreateUbiLibFileHandle failed! error code = "
               << static_cast<int32_t>(get_ubi_lib_fd_result.error());
    return MakeUnexpected(get_ubi_lib_fd_result.error());
  }

  // Make sure the kernel is fresh enough and this feature is supported.
  struct ubi_info ubi_info;
  if (const int32_t ret =
          ubi_get_info(get_ubi_lib_fd_result.value().GetValue(), &ubi_info);
      ret != 0) {
    LOG(ERROR) << "ubi_get_info failed! error code = " << ret;
    return MakeUnexpected(
        ErrorCode::kCheckKernelSupportCannotGetUbiInformationError);
  }

  if (ubi_info.ctrl_major == -1) {
    LOG(ERROR) << "Mtd Attach Detach feature is not supported by the kernel";
    return MakeUnexpected(
        ErrorCode::kCheckKernelSupportAttachDetachFeatureIsNotSupported);
  }

  return std::move(get_ubi_lib_fd_result.value());
}

// Attach
UbiDevice::Result UbiDevice::Attach(void) {
  int ret;
  struct ubi_attach_request req;

  const auto lib_ubi = OpenLibUbiForAttachDetach();
  if (lib_ubi.hasError()) {
    return MakeUnexpected(static_cast<int32_t>(lib_ubi.error()));
  }
  libubi_t lib_ubi_fd = lib_ubi.value().GetValue();

  req.mtd_dev_node = nullptr;
  req.dev_num = kAttachDefaultDevNum;
  req.mtd_num = mtd_num_;
  req.vid_hdr_offset = kAttachDefaultVidHdrOffset;
  req.max_beb_per1024 = kAttachDefaultMaxBebPer1024;

  ret = RetryOnEbusy([lib_ubi_fd, &req]() {
    return ubi_attach(lib_ubi_fd, kDefaultCtrlDev.data(), &req);
  });
  if (ret < 0) {
    LOG(ERROR) << "ubi_attach failed! error code = " << ret
               << " mtd_num=" << mtd_num_ << " errno=" << errno << " ("
               << strerror(errno) << ")";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kAttachCannotAttachMtdDevice));
  }

  // get UBI dev number
  int ubi_dev_num;
  ret = mtd_num2ubi_dev(lib_ubi_fd, mtd_num_, &ubi_dev_num);
  if (ret) {
    LOG(ERROR) << "mtd_num2ubi_dev failed! error code = " << ret
               << " mtd_num=" << mtd_num_;
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kAttachMtdNumToUbiError));
  }

  ubi_device_file_name_ =
      std::string(kUbiDeviceFilePrefix) + std::to_string(ubi_dev_num);
  is_attached_ = true;

  return Unit{};
}

// Detach
UbiDevice::Result UbiDevice::Detach(void) {
  int ret = 0;

  const auto lib_ubi = OpenLibUbiForAttachDetach();
  if (lib_ubi.hasError()) {
    return MakeUnexpected(static_cast<int32_t>(lib_ubi.error()));
  }
  libubi_t lib_ubi_fd = lib_ubi.value().GetValue();

  ret = RetryOnEbusy([lib_ubi_fd, mtd_num = mtd_num_]() {
    return ubi_detach_mtd(lib_ubi_fd, kDefaultCtrlDev.data(), mtd_num);
  });
  if (ret != 0) {
    LOG(ERROR) << "ubi_detach_mtd failed! error code = " << ret
               << " mtd_num_=" << mtd_num_ << " errno=" << errno << " ("
               << strerror(errno) << ")";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kDetachCannotDetachMtdDeviceError));
  }

  return Unit{};
}

// MakeVolume
UbiDevice::Result UbiDevice::MakeVolume(const std::string& vol_name,
                                        uint32_t size_in_bytes) {
  int ret = 0;
  struct ubi_dev_info dev_info;
  struct ubi_mkvol_request req = {};

  // get UBI lib file descriptor
  auto get_ubi_lib_fd_result = CreateUbiLibFileHandle();
  if (get_ubi_lib_fd_result.hasError()) {
    LOG(ERROR) << "CreateUbiLibFileHandle failed! error code = "
               << static_cast<int32_t>(get_ubi_lib_fd_result.error());
    return MakeUnexpected(static_cast<int32_t>(get_ubi_lib_fd_result.error()));
  }
  libubi_t lib_ubi_fd = get_ubi_lib_fd_result.value().GetValue();

  // ubi probe node
  auto ubi_probe_node_result = UbiProbeNode(lib_ubi_fd, ubi_device_file_name_);
  if (ubi_probe_node_result.hasError()) {
    LOG(ERROR) << "UbiProbeNode failed! error code = "
               << static_cast<int32_t>(ubi_probe_node_result.error())
               << "ubi_device_file_name_=" << ubi_device_file_name_;
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kUbiProbeNodeFailedError));
  }

  ret = ubi_get_dev_info(lib_ubi_fd, ubi_device_file_name_.c_str(), &dev_info);
  if (ret) {
    LOG(ERROR) << "ubi_get_dev_info failed! cannot get information about UBI "
                  "device. ubi_device_file_name_="
               << ubi_device_file_name_;
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kMakeVolumeUbiGetDevInfoError));
  }

  if (dev_info.avail_bytes == 0) {
    LOG(ERROR) << "UBI device does not have free logical eraseblocks. "
                  "ubi_device_file_name_="
               << ubi_device_file_name_;
    return MakeUnexpected(static_cast<int32_t>(
        ErrorCode::kMakeVolumeUbiDeviceNotEnoughFreeLogicalEraseblocksError));
  }

  req.vol_id = kMakeVolDefaultVolId;
  req.alignment = kMakeVolDefaultAlignment;
  req.bytes = (size_in_bytes == 0 ? dev_info.avail_bytes : size_in_bytes);
  // req.bytes = size_in_bytes;
  req.vol_type = kMakeVolDefaultVolType;
  req.name = vol_name.c_str();

  ret = RetryOnEbusy(
      [lib_ubi_fd, &ubi_device_file_name = ubi_device_file_name_, &req]() {
        return ubi_mkvol(lib_ubi_fd, ubi_device_file_name.c_str(), &req);
      });
  if (ret < 0) {
    LOG(ERROR) << "ubi_mkvol failed! ubi_device_file_name_="
               << ubi_device_file_name_ << " name=" << req.name
               << " size=" << req.bytes << " errno=" << errno << " ("
               << strerror(errno) << ")";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kMakeVolumeGeneralError));
  }

  return Unit{};
}

// RemoveVolume
UbiDevice::Result UbiDevice::RemoveVolume(const std::string& vol_name,
                                          bool is_to_print_log_error) {
  int ret = 0;

  const auto volume = FindVolume(vol_name, is_to_print_log_error);
  if (volume.hasError()) {
    return MakeUnexpected(static_cast<int32_t>(volume.error()));
  }
  libubi_t lib_ubi_fd = volume.value().lib_ubi.GetValue();
  const ubi_vol_info& vol_info = volume.value().info;

  ret = RetryOnEbusy([lib_ubi_fd, &ubi_device_file_name = ubi_device_file_name_,
                      vol_id = vol_info.vol_id]() {
    return ubi_rmvol(lib_ubi_fd, ubi_device_file_name.c_str(), vol_id);
  });
  if (ret) {
    if (is_to_print_log_error) {
      LOG(ERROR) << "ubi_rmvol_nm failed! cannot UBI remove volume. UBI device="
                 << ubi_device_file_name_ << " volume_id=" << vol_info.vol_id
                 << " ret=" << ret << " errno=" << errno << " ("
                 << strerror(errno) << ")";
    }
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kRemoveVolumeGeneralError));
  }

  return Unit{};
}

// destructor
UbiDevice::~UbiDevice() {
  if (is_attached_) {
    auto detach_result = Detach();
    if (detach_result.hasError()) {
      LOG(ERROR) << "Detach() failed! "
                 << " error=" << static_cast<int32_t>(detach_result.error());
    }
  }
}

// CreateUbiLibFileHandle
static ubi_device_server::Result<UbiLibFileHandle, UbiDevice::ErrorCode>
CreateUbiLibFileHandle() {
  libubi_t libubi_fd = libubi_open();
  if (!libubi_fd) {
    if (errno == 0) {
      LOG(ERROR) << "libubi_open failed! UBI is not present in the system";
      return MakeUnexpected(
          UbiDevice::ErrorCode::kOpenLibUbiUbiIsNotPresentInTheSystem);
    }
    LOG(ERROR) << "libubi_open failed! cannot open libubi";
    return MakeUnexpected(
        UbiDevice::ErrorCode::kOpenLibUbiCannotOpenLibubiError);
  }

  return UbiLibFileHandle(libubi_fd);
}

// CreateMtdLibFileHandle
static ubi_device_server::Result<MtdLibFileHandle, UbiDevice::ErrorCode>
CreateMtdLibFileHandle() {
  libmtd_t libmtd_fd = libmtd_open();
  if (!libmtd_fd) {
    if (errno == 0) {
      LOG(ERROR) << "libmtd_open failed! MTD is not present in the system";
      return MakeUnexpected(
          UbiDevice::ErrorCode::kOpenLibMtdMtdIsNotPresentInTheSystem);
    }
    LOG(ERROR) << "libmtd_open failed! cannot open libmtd";
    return MakeUnexpected(
        UbiDevice::ErrorCode::kOpenLibMtdCannotOpenLibmtdError);
  }

  return MtdLibFileHandle(libmtd_fd);
}

// CreateCStyleFileHandle
static ubi_device_server::Result<CStyleFileHandle, UbiDevice::ErrorCode>
CreateCStyleFileHandle(const std::string& file_name, int32_t mode) {
  int fd = open(file_name.c_str(), mode);
  if (fd == -1) {
    LOG(ERROR) << "open " << file_name << " failed! mode= " << mode;
    return MakeUnexpected(UbiDevice::ErrorCode::kCannotOpenMtdDeviceFileError);
  }

  return CStyleFileHandle(fd);
}

ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::GetMtdInfo(
    libmtd_t lib_mtd_fd, const std::string& mtd_device_file_name,
    mtd_dev_info& mtd) {
  mtd_info mtd_info = {};
  // mtd_get_info
  if (auto ret = mtd_get_info(lib_mtd_fd, &mtd_info); ret != 0) {
    LOG(ERROR)
        << "mtd_get_info failed! cannot get MTD information. error code = "
        << ret;
    return MakeUnexpected(ErrorCode::kFormatMtdGetInfoFailureError);
  }

  if (!mtd_info.sysfs_supported) {
    /*
     * Linux kernels older than 2.6.30 did not support sysfs
     * interface, and it is impossible to find out sub-page
     * size in these kernels.
     */
    LOG(WARNING) << "your MTD system is old and it is impossible to detect "
                    "sub-page size. Use -s to get rid of this warning"
                 << " assume sub-page to be << mtd.subpage_size";
  }

  // mtd_get_dev_info

  if (auto ret =
          mtd_get_dev_info(lib_mtd_fd, mtd_device_file_name.c_str(), &mtd);
      ret != 0) {
    LOG(ERROR) << "mtd_get_dev_info failed! cannot get information about "
               << mtd_device_file_name << " error code = " << ret;
    return MakeUnexpected(ErrorCode::kFormatMtdGetDevInfoFailureError);
  }

  // is power of 2 validation
  if (!is_power_of_2(mtd.min_io_size)) {
    LOG(ERROR) << "min. I/O size is " << mtd.min_io_size
               << " but should be power of 2";
    return MakeUnexpected(ErrorCode::kFormatMinIoSizeNotPowerOf2Error);
  }

  // validate the mtd file is writable
  if (!mtd.writable) {
    LOG(ERROR) << mtd_device_file_name << " is a read-only device";
    return MakeUnexpected(ErrorCode::kFormatMtdDeviceIsAReadOnlyDeviceError);
  }

  return CheckIsNotAttachedToUbi(mtd.mtd_num);
}

// Format
ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::Format(
    MtdTable::MtdNum mtd_num) {
  // get MTD lib file descriptor
  auto get_mtd_lib_fd_result = CreateMtdLibFileHandle();
  if (get_mtd_lib_fd_result.hasError()) {
    LOG(ERROR) << "CreateMtdLibFileHandle failed! error code = "
               << static_cast<int32_t>(get_mtd_lib_fd_result.error());
    return MakeUnexpected(get_mtd_lib_fd_result.error());
  }
  libmtd_t lib_mtd_fd = get_mtd_lib_fd_result.value().GetValue();

  // combine mtd device file name
  std::string mtd_device_file_name =
      std::string(kMtdDeviceFilePrefix) + std::to_string(mtd_num);

  mtd_dev_info mtd = {};
  if (auto res = GetMtdInfo(lib_mtd_fd, mtd_device_file_name, mtd); !res) {
    return MakeUnexpected(res.error());
  }

  // get MTD device file descriptor
  auto mode = O_RDWR;
  auto create_c_style_fd_result =
      CreateCStyleFileHandle(mtd_device_file_name, mode);
  if (create_c_style_fd_result.hasError()) {
    LOG(ERROR) << "CreateCStyleFileHandle failed! error code = "
               << static_cast<int32_t>(create_c_style_fd_result.error())
               << "mtd_device_file_name=" << mtd_device_file_name
               << "mode=" << mode;
    return MakeUnexpected(create_c_style_fd_result.error());
  }
  FormatAttr format_attr;
  format_attr.node_fd = create_c_style_fd_result.value().GetValue();

  LOG(INFO) << "\n**** UBI Formatting mtd" << mtd_num << "****";

  auto maybe_ubi_scan_info = GetUbiScanInfo(mtd, format_attr);
  if (maybe_ubi_scan_info.hasError()) {
    return MakeUnexpected(maybe_ubi_scan_info.error());
  }
  ubi_scan_info* si = maybe_ubi_scan_info.value().GetValue();

  struct ubigen_info ui;
  ubigen_info_init(&ui, mtd.eb_size, mtd.min_io_size, mtd.subpage_size,
                   format_attr.vid_hdr_offs, format_attr.ubi_ver,
                   format_attr.image_seq);

  if (si->vid_hdr_offs != -1 && ui.vid_hdr_offs != si->vid_hdr_offs) {
    /*
     * what we read from flash and what we calculated using
     * min. I/O unit size and sub-page size differs.
     */
    LOG(WARNING) << "VID header and data offsets on flash are "
                 << si->vid_hdr_offs << " and " << si->data_offs
                 << " which is different to requested offsets "
                 << ui.vid_hdr_offs << " and " << ui.data_offs
                 << ". use new offsets " << ui.vid_hdr_offs << " and "
                 << ui.data_offs;

    ubigen_info_init(&ui, mtd.eb_size, mtd.min_io_size, 0, si->vid_hdr_offs,
                     format_attr.ubi_ver, format_attr.image_seq);
  }

  return FormatExec(lib_mtd_fd, &mtd, &ui, si, 0, format_attr);
}

// FormatExec
ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::FormatExec(
    libmtd_t lib_mtd_fd, const struct mtd_dev_info* mtd,
    const struct ubigen_info* ui, ubi_scan_info* si, int start_eb,
    const struct FormatAttr& format_attr) {
  auto ret = 0;
  auto eb1 = -1, eb2 = -1;
  long long ec1 = -1, ec2 = -1;

  auto write_size = UBI_EC_HDR_SIZE + mtd->subpage_size - 1;
  write_size /= mtd->subpage_size;
  write_size *= mtd->subpage_size;

  auto ptr = std::make_unique<uint8_t[]>(write_size);
  auto hdr = reinterpret_cast<struct ubi_ec_hdr*>(ptr.get());

  std::memset(hdr, 0xFF, write_size);

  for (int eb = start_eb; eb < mtd->eb_cnt; eb++) {
    long long ec;

    if (si->ec[eb] == EB_BAD) {
      continue;
    }

    if (format_attr.override_ec) {
      ec = format_attr.ec;
    } else if (si->ec[eb] <= EC_MAX) {
      ec = si->ec[eb] + 1;
    } else {
      ec = si->mean_ec;
    }
    ubigen_init_ec_hdr(ui, hdr, ec);

    ret = mtd_erase(lib_mtd_fd, mtd, format_attr.node_fd, eb);

    if (ret) {
      LOG(ERROR) << "failed to erase eraseblock=" << eb << "ret=" << ret
                 << "errno=" << errno;
      if (errno != EIO) {
        return MakeUnexpected(ErrorCode::kFormatFailedToEraseEraseblockError);
      }

      auto mark_bad_result = MarkBadBlocks(mtd, si, eb, format_attr.node_fd);
      if (mark_bad_result.hasError()) {
        LOG(ERROR) << "MarkBadBlocks failed! error code = "
                   << static_cast<int32_t>(mark_bad_result.error())
                   << " eb=" << eb;
        return MakeUnexpected(ErrorCode::kFormatMarkBadFailedError);
      }

      continue;
    }

    if ((eb1 == -1 || eb2 == -1)) {
      if (eb1 == -1) {
        eb1 = eb;
        ec1 = ec;
      } else if (eb2 == -1) {
        eb2 = eb;
        ec2 = ec;
      }
      continue;
    }

    ret = mtd_write(lib_mtd_fd, mtd, format_attr.node_fd, eb, 0, hdr,
                    write_size, NULL, 0, 0);

    if (ret) {
      LOG(ERROR) << "cannot write EC header (" << write_size
                 << " bytes buffer) to eraseblock " << eb << "ret=" << ret
                 << "errno=" << errno;

      if (errno != EIO) {
        if (format_attr.subpage_size != mtd->min_io_size) {
          LOG(ERROR) << "may be sub-page size is incorrect?";
          return MakeUnexpected(ErrorCode::kFormatCannotWriteEcHeader);
        }
      }
      ret = mtd_torture(lib_mtd_fd, mtd, format_attr.node_fd, eb);
      if (ret) {
        auto mark_bad_result = MarkBadBlocks(mtd, si, eb, format_attr.node_fd);
        if (mark_bad_result.hasError()) {
          LOG(ERROR) << "MarkBadBlocks failed! error code = "
                     << static_cast<int32_t>(mark_bad_result.error())
                     << " eb=" << eb;
          return MakeUnexpected(ErrorCode::kFormatMarkBadFailedError);
        }
      }
      continue;
    }
  }

  if (eb1 == -1 || eb2 == -1) {
    LOG(ERROR) << "no eraseblocks for volume table";
    return MakeUnexpected(ErrorCode::kFormatNoEraseblocksForVolumeTableError);
  }

  struct ubi_vtbl_record* vtbl = ubigen_create_empty_vtbl(ui);
  if (!vtbl) {
    LOG(ERROR) << "ubigen_create_empty_vtbl failed!";
    return MakeUnexpected(ErrorCode::kFormatUbigenCreateEmptyVtblError);
  }

  MallocUniquePtr<struct ubi_vtbl_record> vtbl_unique_ptr(vtbl);

  ret = ubigen_write_layout_vol(ui, eb1, eb2, ec1, ec2, vtbl_unique_ptr.get(),
                                format_attr.node_fd);

  if (ret) {
    LOG(ERROR) << "cannot write layout volume";
    return MakeUnexpected(ErrorCode::kFormatCannotWriteLayoutVolume);
  }

  return Unit{};
}

// MarkBadBlocks
ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::MarkBadBlocks(
    const struct mtd_dev_info* mtd, struct ubi_scan_info* si, int eb,
    int mtd_device_fd) {
  auto ret = 0;

  if (!mtd->bb_allowed) {
    LOG(ERROR) << "bad blocks not supported by this flash";
    return MakeUnexpected(
        ErrorCode::kFormatBadBlockNotSupportedByThisFlashError);
  }

  ret = mtd_mark_bad(mtd, mtd_device_fd, eb);
  if (ret) {
    LOG(ERROR) << "mtd_mark_bad failed! ret=" << ret << "eb=" << eb;
    return MakeUnexpected(ErrorCode::kFormatMtdMarkBadFailedError);
  }

  si->bad_cnt += 1;
  si->ec[eb] = EB_BAD;

  auto consecutive_bad_check_result = ConsecutiveBadBlocksCheck(eb);
  if (consecutive_bad_check_result.hasError()) {
    LOG(ERROR) << "ConsecutiveBadBlocksCheck failed! error code = "
               << static_cast<int32_t>(consecutive_bad_check_result.error())
               << " eb=" << eb;
    return MakeUnexpected(ErrorCode::kFormatConsecutiveBadCheckError);
  }
  return Unit{};
}

// ConsecutiveBadBlocksCheck
ubi_device_server::Result<Unit, UbiDevice::ErrorCode>
UbiDevice::ConsecutiveBadBlocksCheck(int eb) {
  static int consecutive_bad_blocks = 1;
  static int prev_bb = -1;

  if (prev_bb == -1) {
    prev_bb = eb;
  }

  if (eb == prev_bb + 1) {
    consecutive_bad_blocks += 1;
  } else {
    consecutive_bad_blocks = 1;
  }

  prev_bb = eb;

  if (consecutive_bad_blocks >= kMaxConsecutiveBadBlocks) {
    LOG(ERROR) << "consecutive bad blocks exceed limit: "
               << kMaxConsecutiveBadBlocks << " bad flash?";
    return MakeUnexpected(
        ErrorCode::kFormatConsecutiveBadBlocksExceedLimitError);
  }

  return Unit{};
}

// UpdateVolume
UbiDevice::Result UbiDevice::UpdateVolume(
    const std::string& vol_name, const std::string& ubifs_image_file_str,
    uint32_t skip_bytes, uint32_t size) {
  int ret = 0;

  // check that image file exists
  std::ifstream f(ubifs_image_file_str);
  if (!f.good()) {
    LOG(ERROR) << ubifs_image_file_str << " not exist!";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kUpdateVolUbifsImageFileNotExistError));
  }

  const auto volume = FindVolume(vol_name, true);
  if (volume.hasError()) {
    return MakeUnexpected(static_cast<int32_t>(volume.error()));
  }
  libubi_t lib_ubi_fd = volume.value().lib_ubi.GetValue();
  const ubi_vol_info& vol_info = volume.value().info;

  std::string ubi_volume_file_name =
      ubi_device_file_name_ + "_" + std::to_string(vol_info.vol_id);

  LOG(INFO) << "\n**** UBI updating volume " << vol_name << " ("
            << ubi_volume_file_name << ") ****";

  auto buf = std::make_unique<char[]>(vol_info.leb_size);

  // calc the amount of bytes to update
  long long bytes = 0;

  if (size > 0) {
    bytes = size;
  } else {
    struct stat st;
    ret = stat(ubifs_image_file_str.c_str(), &st);
    if (ret < 0) {
      LOG(ERROR) << "stat failed on " << ubifs_image_file_str;
      return MakeUnexpected(
          static_cast<int32_t>(ErrorCode::kUpdateVolStatFailedError));
    }

    bytes = st.st_size - skip_bytes;
  }

  if (bytes > vol_info.rsvd_bytes) {
    LOG(ERROR) << ubifs_image_file_str << " size=" << bytes
               << " will not fit volume=" << ubi_volume_file_name
               << " size= " << vol_info.rsvd_bytes;

    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kUpdateVolNoSpaceError));
  }

  // create fd for ubi volume file
  auto mode = O_RDWR;
  auto create_ubi_vol_fd_result =
      CreateCStyleFileHandle(ubi_volume_file_name, mode);
  if (create_ubi_vol_fd_result.hasError()) {
    LOG(ERROR) << "CreateCStyleFileHandle failed! error code = "
               << static_cast<int32_t>(create_ubi_vol_fd_result.error())
               << "ubi_volume_file_name=" << ubi_volume_file_name
               << "mode=" << mode;
    return MakeUnexpected(
        static_cast<int32_t>(create_ubi_vol_fd_result.error()));
  }
  int fd_vol = create_ubi_vol_fd_result.value().GetValue();

  // create fd for ubifs image file
  mode = O_RDONLY;
  auto create_ubifs_image_fd_result =
      CreateCStyleFileHandle(ubifs_image_file_str, mode);
  if (create_ubifs_image_fd_result.hasError()) {
    LOG(ERROR) << "CreateCStyleFileHandle failed! error code = "
               << static_cast<int32_t>(create_ubifs_image_fd_result.error())
               << "ubifs_image_file_str=" << ubifs_image_file_str
               << "mode=" << mode;
    return MakeUnexpected(
        static_cast<int32_t>(create_ubifs_image_fd_result.error()));
  }
  int fd_image = create_ubifs_image_fd_result.value().GetValue();

  if (skip_bytes > 0) {
    if (lseek(fd_image, skip_bytes, SEEK_CUR) == -1) {
      LOG(ERROR) << "lseek input by " << skip_bytes << " failed!";
      return MakeUnexpected(
          static_cast<int32_t>(ErrorCode::kUpdateVolLseekOnImageFdFailedError));
    }
  }

  // start volume
  ret = RetryOnEbusy([lib_ubi_fd, fd_vol, bytes]() {
    return ubi_update_start(lib_ubi_fd, fd_vol, bytes);
  });
  if (ret != 0) {
    LOG(ERROR) << "ubi_update_start failed! cannot start volume "
               << ubi_volume_file_name << " update. Error code " << ret
               << " errno=" << errno << " (" << strerror(errno) << ")";
    return MakeUnexpected(static_cast<int32_t>(
        ErrorCode::kUpdateVolCannotCannotStartVolumeError));
  }

  int sav_bytes = bytes;  // for info log

  // write UBIFS image to ubi volume
  while (bytes) {
    ssize_t size;
    int to_copy = min(vol_info.leb_size, bytes);

    size = read(fd_image, buf.get(), to_copy);

    if (size <= 0) {
      // 0 is the end of the file, and errno is left from an earlier call
      if (size < 0 && errno == EINTR) {
        LOG(ERROR) << "do not interrupt me!";
        continue;
      } else {
        LOG(ERROR) << "cannot read " << to_copy << " bytes from "
                   << ubifs_image_file_str;
        return MakeUnexpected(static_cast<int32_t>(
            ErrorCode::kUpdateVolCannotReadFromUbifsImageFileError));
      }
    }

    auto ubi_write_result =
        UbiWrite(fd_vol, buf.get(), size, ubi_volume_file_name);
    if (ubi_write_result.hasError()) {
      LOG(ERROR) << "UbiWrite failed! error code = "
                 << static_cast<int32_t>(ubi_write_result.error())
                 << "size=" << size << "fd_vol=" << fd_vol;
      return MakeUnexpected(
          static_cast<int32_t>(ErrorCode::kUpdateVolUbiWriteFailedError));
    }
    bytes -= size;
  }

  LOG(INFO) << "UBI update volume operation finished successfully"
            << " ubi volume file name=" << ubi_volume_file_name
            << " ubifs image file name=" << ubifs_image_file_str
            << " image file size=" << sav_bytes
            << " volume reserved bytes=" << vol_info.rsvd_bytes;

  return Unit{};
}

// UbiWrite
ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::UbiWrite(
    int32_t fd, const char* buf, ssize_t size,
    const std::string& ubi_volume_file_name) const {
  int ret_size;

  while (size) {
    ret_size = write(fd, buf, size);
    if (ret_size < 0) {
      if (errno == EINTR) {
        LOG(WARNING) << "do not interrupt me!";
        continue;
      }

      LOG(ERROR) << "cannot write " << size << " bytes to volume "
                 << ubi_volume_file_name;
      return MakeUnexpected(ErrorCode::kUbiWriteFailedError);
    }

    if (ret_size == 0) {
      LOG(ERROR) << "cannot write " << size << " bytes to volume "
                 << ubi_volume_file_name;
      return MakeUnexpected(ErrorCode::kUbiWriteFailedError);
    }

    size -= ret_size;
    buf += ret_size;
  }

  return Unit{};
}

// GetUbiVolumeFile
ubi_device_server::Result<std::string, UbiDevice::ErrorCode>
UbiDevice::GetUbiVolumeFile(const std::string& vol_name) const {
  const auto volume = FindVolume(vol_name, true);
  if (volume.hasError()) {
    return MakeUnexpected(volume.error());
  }
  return ubi_device_file_name_ + "_" +
         std::to_string(volume.value().info.vol_id);
}

// FindVolume
ubi_device_server::Result<UbiDevice::UbiVolume, UbiDevice::ErrorCode>
UbiDevice::FindVolume(const std::string& vol_name,
                      bool is_to_print_log_error) const {
  auto get_ubi_lib_fd_result = CreateUbiLibFileHandle();
  if (get_ubi_lib_fd_result.hasError()) {
    if (is_to_print_log_error) {
      LOG(ERROR) << "CreateUbiLibFileHandle failed! error code = "
                 << static_cast<int32_t>(get_ubi_lib_fd_result.error());
    }
    return MakeUnexpected(get_ubi_lib_fd_result.error());
  }
  libubi_t lib_ubi_fd = get_ubi_lib_fd_result.value().GetValue();

  if (const auto ubi_probe_node_result = UbiProbeNode(
          lib_ubi_fd, ubi_device_file_name_, is_to_print_log_error);
      ubi_probe_node_result.hasError()) {
    if (is_to_print_log_error) {
      LOG(ERROR) << "UbiProbeNode failed! error code = "
                 << static_cast<int32_t>(ubi_probe_node_result.error())
                 << " ubi_device_file_name_=" << ubi_device_file_name_;
    }
    return MakeUnexpected(ErrorCode::kUbiProbeNodeFailedError);
  }

  struct ubi_dev_info dev_info;
  if (const int32_t ret = ubi_get_dev_info(
          lib_ubi_fd, ubi_device_file_name_.c_str(), &dev_info);
      ret != 0) {
    if (is_to_print_log_error) {
      LOG(ERROR) << "ubi_get_dev_info failed! cannot get information about UBI "
                    "device. ubi_device_file_name_="
                 << ubi_device_file_name_ << " ret=" << ret;
    }
    return MakeUnexpected(
        ErrorCode::kRemoveVolumeCannotFindInformationAboutUbiDeviceError);
  }

  UbiVolume volume{std::move(get_ubi_lib_fd_result.value()), {}};
  if (const int32_t ret = ubi_get_vol_info1_nm(lib_ubi_fd, dev_info.dev_num,
                                               vol_name.c_str(), &volume.info);
      ret != 0) {
    if (is_to_print_log_error) {
      LOG(ERROR)
          << "ubi_get_vol_info1_nm failed! cannot find UBI volume. UBI device="
          << ubi_device_file_name_ << " dev_num=" << dev_info.dev_num
          << " ret=" << ret;
    }
    return MakeUnexpected(ErrorCode::kCannotFindUbiVolumeError);
  }
  return volume;
}

// UbiProbeNode
ubi_device_server::Result<Unit, UbiDevice::ErrorCode> UbiDevice::UbiProbeNode(
    libubi_t lib_ubi_fd, const std::string& ubi_device_file_name,
    bool is_to_print_log_error) const {
  int ret = 0;

  ret = ubi_probe_node(lib_ubi_fd, ubi_device_file_name_.c_str());
  if (ret == 2) {
    if (is_to_print_log_error) {
      LOG(ERROR) << "ubi_probe_node failed! " << ubi_device_file_name_
                 << " is an UBI volume node, not an UBI device node";
    }
    return MakeUnexpected(ErrorCode::kNotAnUbiDeviceNodeError);
  } else if (ret < 0) {
    if (errno == ENODEV) {
      if (is_to_print_log_error) {
        LOG(ERROR) << "ubi_probe_node failed! " << ubi_device_file_name_
                   << " is not an UBI device node. ret=" << ret;
      }
      return MakeUnexpected(ErrorCode::kNotAnUbiDeviceNodeError);
    } else {
      if (is_to_print_log_error) {
        LOG(ERROR) << "ubi_probe_node failed! "
                   << " ubi_device_file_name_=" << ubi_device_file_name_
                   << " ret=" << ret;
      }
      return MakeUnexpected(ErrorCode::kProbeNodeError);
    }
  }

  return Unit{};
}

// MountVolume
UbiDevice::Result UbiDevice::MountVolume(
    const std::string& vol_name, const std::filesystem::path& dir_to_mount) {
  auto get_ubi_vol_file_result = GetUbiVolumeFile(vol_name);
  if (get_ubi_vol_file_result.hasError()) {
    LOG(ERROR) << "GetUbiVolumeFile failed! error code = "
               << static_cast<int32_t>(get_ubi_vol_file_result.error())
               << "vol_name=" << vol_name;
    return MakeUnexpected(
        static_cast<int32_t>(get_ubi_vol_file_result.error()));
  }

  std::string ubi_volume_file_name = std::move(get_ubi_vol_file_result.value());

  // verify a dir for mount exists
  if (!std::filesystem::exists(dir_to_mount)) {
    std::error_code error_code;
    if (!std::filesystem::create_directory(dir_to_mount, error_code)) {
      LOG(ERROR) << "std::filesystem::create_directory failed! dir="
                 << dir_to_mount << " error_code=" << error_code;
      return MakeUnexpected(
          static_cast<int32_t>(ErrorCode::kMountVolumeCreateDirFailedError));
    }
  }

  if (auto ret = RetryOnEbusy([&ubi_volume_file_name, &dir_to_mount]() {
        return mount(ubi_volume_file_name.c_str(), dir_to_mount.c_str(),
                     "ubifs", 0, nullptr);
      });
      ret != 0) {
    LOG(ERROR) << "mount failed! "
               << " ubi_volume_full_file_name_=" << ubi_volume_file_name
               << " dir_to_mount=" << dir_to_mount << " errno=" << errno << " ("
               << strerror(errno) << ")";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kMountVolumeMountFailedError));
  }
  return Unit{};
}

// UnmountVolume
UbiDevice::Result UbiDevice::UnmountVolume(
    const std::filesystem::path& dir_to_unmount) {
  if (auto ret = RetryOnEbusy(
          [&dir_to_unmount]() { return umount(dir_to_unmount.c_str()); });
      ret != 0) {
    LOG(ERROR) << "umount failed! "
               << "dir_to_unmount=" << dir_to_unmount << " errno=" << errno
               << " (" << strerror(errno) << ")";
    return MakeUnexpected(
        static_cast<int32_t>(ErrorCode::kUnmountVolumeUmountFailedError));
  }

  return Unit{};
}

UbiDevice::Result UbiDevice::Format(void) {
  auto format_result = Format(mtd_num_);
  if (format_result.hasError()) {
    LOG(ERROR) << "Format failed! "
               << "mtd_num_=" << mtd_num_
               << "error=" << static_cast<int32_t>(format_result.error());

    return MakeUnexpected(static_cast<int32_t>(format_result.error()));
  }

  return Unit{};
}

ubi_device_server::Result<Unit, UbiDevice::ErrorCode>
UbiDevice::CheckIsNotAttachedToUbi(IMtdTable::MtdNum mtd_num) {
  // get UBI lib file descriptor
  auto get_ubi_lib_fd_result = CreateUbiLibFileHandle();
  if (get_ubi_lib_fd_result.hasError()) {
    LOG(ERROR) << "CreateUbiLibFileHandle failed! error code = "
               << static_cast<int32_t>(get_ubi_lib_fd_result.error());
    return MakeUnexpected(get_ubi_lib_fd_result.error());
  }
  libubi_t lib_ubi_fd = get_ubi_lib_fd_result.value().GetValue();

  auto ubi_dev_num = 0;

  // check that the mtd device is not already attached to a UBI device
  if (auto ret = mtd_num2ubi_dev(lib_ubi_fd, mtd_num, &ubi_dev_num); ret == 0) {
    LOG(ERROR) << "mtd" << mtd_num << "is already attached to ubi"
               << ubi_dev_num << " and needs to be detached first";
    return MakeUnexpected(
        ErrorCode::kFormatMtdDeviceIsAlreadyAttachedToUbiDeviceError);
  }

  return Unit{};
}

template <typename Operation>
int32_t UbiDevice::RetryOnEbusy(Operation&& operation) const {
  uint32_t retry_count = 0;
  int32_t retry_ret = 0;

  while (retry_count < kRetryMaxAttempts) {
    retry_ret = operation();

    // Break if: success or non-EBUSY error
    if (retry_ret == 0 || errno != EBUSY) {
      break;
    }

    // Increment counter before checking if we should sleep
    ++retry_count;

    // Only sleep if we haven't reached max attempts yet
    if (retry_count < kRetryMaxAttempts) {
      std::this_thread::sleep_for(std::chrono::milliseconds(kRetryDelayMs));
    }
  }

  return retry_ret;
}

}  // namespace ubi_device_server
