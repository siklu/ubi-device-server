// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 *
 * The protocol between ubi-device-server and its client.
 *
 * Transport: a Unix stream socket, kSocketPath. One connection carries one
 * request and its response, then both sides close it. The client keeps its
 * side open for writing until it has the response: a server that sees the
 * client close drops the request, since nobody waits for it. The server keeps
 * the UBI device that kInit created between connections, until kDestroy or the
 * next kInit.
 *
 * Request:  RequestHeader, then arguments_size bytes of arguments.
 * Response: Response.
 * EncodeRequestHeader(), DecodeRequestHeader(), EncodeResponse() and
 * DecodeResponse() are the only code that turns them into bytes and back.
 * ArgumentWriter and ArgumentReader are the only code for the arguments.
 *
 * Arguments follow one another without padding, in the order listed at each
 * command:
 *   string - uint32_t length, then that many bytes, no terminating null
 *   bool   - one byte, 0 or 1
 *   int64  - int64_t
 *
 * Both ends run on the same machine, so integers are in host byte order.
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ubi_device_protocol {

constexpr std::string_view kSocketPath{"/run/ubi-device-server.sock"};

// The bytes "UBI1" on a little-endian machine. Change it when the format
// changes.
constexpr uint32_t kRequestMagic = 0x31494255;

// Enough for two paths of PATH_MAX (4096) and the other arguments. The server
// refuses a request that announces more.
constexpr uint32_t kMaxArgumentsSize = 16 * 1024;

enum class Command : uint32_t {
  // string mtd_device_name, bool is_to_format_first
  kInit = 1,
  // no arguments
  kDestroy = 2,
  // string vol_name, string dir_to_mount
  kMountVolume = 3,
  // string dir_to_unmount
  kUnmountVolume = 4,
  // string vol_name, int64 size_in_bytes
  kMakeVolume = 5,
  // string vol_name, bool is_to_print_log_error
  kRemoveVolume = 6,
  // string vol_name, string ubifs_image_file, int64 skip_bytes, int64 size
  kUpdateVolume = 7,
  // no arguments
  kFormat = 8,
  // no arguments
  kAttach = 9,
  // no arguments
  kDetach = 10,
};

struct RequestHeader {
  uint32_t magic;
  uint32_t command;
  uint32_t arguments_size;
};
static_assert(sizeof(RequestHeader) == 3 * sizeof(uint32_t),
              "RequestHeader has padding");

// The failure flag is separate from the code because 0 is a valid error code
// (kNotAnUbiDeviceNodeError).
struct Response {
  uint32_t is_error;  // 0 or 1
  int32_t error_code;
};
static_assert(sizeof(Response) == 2 * sizeof(uint32_t), "Response has padding");

// The bytes of a request header
std::string EncodeRequestHeader(const RequestHeader& header);

// Nothing if bytes is not the size of a request header
std::optional<RequestHeader> DecodeRequestHeader(std::string_view bytes);

// The bytes of a response
std::string EncodeResponse(const Response& response);

// Nothing if bytes is not the size of a response
std::optional<Response> DecodeResponse(std::string_view bytes);

// The error code of a failure that has no code of its own: a malformed
// request, or a command that needs a UBI device before kInit created one.
constexpr int32_t kUnspecifiedError = -1;

// The error codes of the UBI operations. The numbers are part of the protocol.
enum class ErrorCode {
  kNotAnUbiDeviceNodeError,
  kProbeNodeError,
  kCannotOpenMtdDeviceFileError,
  kCannotAllocateMemoryError,
  kCannotFindUbiVolumeError,
  kUbiWriteFailedError,
  kCreateMtdTableCreateFailedError,
  kCreateMtdNameToNumNotFoundError,
  kUbiProbeNodeFailedError,
  kCheckKernelSupportCannotGetUbiInformationError,
  kCheckKernelSupportAttachDetachFeatureIsNotSupported,
  kAttachCannotAttachMtdDevice,
  kAttachMtdNumToUbiError,
  kDetachCannotDetachMtdDeviceError,
  kMakeVolumeUbiGetDevInfoError,
  kMakeVolumeUbiDeviceNotEnoughFreeLogicalEraseblocksError,
  kMakeVolumeGeneralError,
  kRemoveVolumeCannotFindInformationAboutUbiDeviceError,
  kRemoveVolumeGeneralError,
  kFormatMtdSystemIsNotPresentError,
  kFormatMtdGetInfoFailureError,
  kFormatMtdGetDevInfoFailureError,
  kFormatMinIoSizeNotPowerOf2Error,
  kFormatCreateLibUbiFileHandleError,
  kFormatMtdDeviceIsAReadOnlyDeviceError,
  kFormatMtdDeviceIsAlreadyAttachedToUbiDeviceError,
  kFormatUbiScanFailureError,
  kFormatBadEraseblocksAfterScanError,
  kFormatTooFewNonBadEraseBlocksAfterScanError,
  kFormatFailedToEraseEraseblockError,
  kFormatMarkBadFailedError,
  kFormatBadBlockNotSupportedByThisFlashError,
  kFormatMtdMarkBadFailedError,
  kFormatConsecutiveBadCheckError,
  kFormatCannotWriteEcHeader,
  kFormatConsecutiveBadBlocksExceedLimitError,
  kFormatNoEraseblocksForVolumeTableError,
  kFormatUbigenCreateEmptyVtblError,
  kFormatCannotWriteLayoutVolume,
  kOpenLibUbiUbiIsNotPresentInTheSystem,
  kOpenLibUbiCannotOpenLibubiError,
  kOpenLibMtdMtdIsNotPresentInTheSystem,
  kOpenLibMtdCannotOpenLibmtdError,
  kUpdateVolUbifsImageFileNotExistError,
  kUpdateVolStatFailedError,
  kUpdateVolNoSpaceError,
  kUpdateVolCannotCannotStartVolumeError,
  kUpdateVolCannotReadFromUbifsImageFileError,
  kUpdateVolUbiWriteFailedError,
  kUpdateVolLseekOnImageFdFailedError,
  kMountVolumeCreateDirFailedError,
  kMountVolumeMountFailedError,
  kUnmountVolumeUmountFailedError,
};

}  // namespace ubi_device_protocol
