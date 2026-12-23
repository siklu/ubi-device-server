// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include "UbiDeviceServer.h"

#include <glog/logging.h>
#include <poll.h>
#include <sys/socket.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

#include "ScopedHandle.h"
#include "UnixSocket.h"

namespace ubi_device_server {

using ubi_device_protocol::ArgumentReader;

namespace {

using ubi_device_protocol::Command;
using ubi_device_protocol::kUnspecifiedError;

// The pause after accept() failed for lack of memory or descriptors, so that
// the server does not spin until they are back
constexpr int32_t kAcceptRetryWaitMs = 1000;

IUbiDeviceOps::Result MalformedRequest(Command command) {
  LOG(ERROR) << "malformed arguments, command="
             << static_cast<uint32_t>(command);
  return MakeUnexpected(kUnspecifiedError);
}

// The protocol carries int64, the UBI operations take uint32_t
std::optional<uint32_t> ReadUint32(ArgumentReader& arguments) {
  const auto value = arguments.ReadInt64();
  if (!value.has_value() || *value < 0 ||
      *value > std::numeric_limits<uint32_t>::max()) {
    return std::nullopt;
  }
  return static_cast<uint32_t>(*value);
}

// The operations of an existing UBI device. Each one reads its arguments.

IUbiDeviceOps::Result MountVolume(IUbiDeviceOps& ubi_device,
                                  ArgumentReader& arguments) {
  const auto vol_name = arguments.ReadString();
  const auto dir_to_mount = arguments.ReadString();
  if (!vol_name.has_value() || !dir_to_mount.has_value() ||
      !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kMountVolume);
  }
  return ubi_device.MountVolume(*vol_name, *dir_to_mount);
}

IUbiDeviceOps::Result UnmountVolume(IUbiDeviceOps& ubi_device,
                                    ArgumentReader& arguments) {
  const auto dir_to_unmount = arguments.ReadString();
  if (!dir_to_unmount.has_value() || !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kUnmountVolume);
  }
  return ubi_device.UnmountVolume(*dir_to_unmount);
}

IUbiDeviceOps::Result MakeVolume(IUbiDeviceOps& ubi_device,
                                 ArgumentReader& arguments) {
  const auto vol_name = arguments.ReadString();
  const auto size_in_bytes = ReadUint32(arguments);
  if (!vol_name.has_value() || !size_in_bytes.has_value() ||
      !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kMakeVolume);
  }
  return ubi_device.MakeVolume(*vol_name, *size_in_bytes);
}

IUbiDeviceOps::Result RemoveVolume(IUbiDeviceOps& ubi_device,
                                   ArgumentReader& arguments) {
  const auto vol_name = arguments.ReadString();
  const auto is_to_print_log_error = arguments.ReadBool();
  if (!vol_name.has_value() || !is_to_print_log_error.has_value() ||
      !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kRemoveVolume);
  }
  return ubi_device.RemoveVolume(*vol_name, *is_to_print_log_error);
}

IUbiDeviceOps::Result UpdateVolume(IUbiDeviceOps& ubi_device,
                                   ArgumentReader& arguments) {
  const auto vol_name = arguments.ReadString();
  const auto ubifs_image_file = arguments.ReadString();
  const auto skip_bytes = ReadUint32(arguments);
  const auto size = ReadUint32(arguments);
  if (!vol_name.has_value() || !ubifs_image_file.has_value() ||
      !skip_bytes.has_value() || !size.has_value() || !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kUpdateVolume);
  }
  return ubi_device.UpdateVolume(*vol_name, *ubifs_image_file, *skip_bytes,
                                 *size);
}

IUbiDeviceOps::Result Format(IUbiDeviceOps& ubi_device,
                             const ArgumentReader& arguments) {
  return arguments.IsAtEnd() ? ubi_device.Format()
                             : MalformedRequest(Command::kFormat);
}

IUbiDeviceOps::Result Attach(IUbiDeviceOps& ubi_device,
                             const ArgumentReader& arguments) {
  return arguments.IsAtEnd() ? ubi_device.Attach()
                             : MalformedRequest(Command::kAttach);
}

IUbiDeviceOps::Result Detach(IUbiDeviceOps& ubi_device,
                             const ArgumentReader& arguments) {
  return arguments.IsAtEnd() ? ubi_device.Detach()
                             : MalformedRequest(Command::kDetach);
}

// Do one of the operations of an existing UBI device
IUbiDeviceOps::Result DoOperation(IUbiDeviceOps& ubi_device, Command command,
                                  ArgumentReader& arguments) {
  switch (command) {
    case Command::kMountVolume:
      return MountVolume(ubi_device, arguments);
    case Command::kUnmountVolume:
      return UnmountVolume(ubi_device, arguments);
    case Command::kMakeVolume:
      return MakeVolume(ubi_device, arguments);
    case Command::kRemoveVolume:
      return RemoveVolume(ubi_device, arguments);
    case Command::kUpdateVolume:
      return UpdateVolume(ubi_device, arguments);
    case Command::kFormat:
      return Format(ubi_device, arguments);
    case Command::kAttach:
      return Attach(ubi_device, arguments);
    case Command::kDetach:
      return Detach(ubi_device, arguments);
    default:
      // Init and Destroy are not operations of an existing device, and the
      // value comes from the socket, so it can be any number
      LOG(ERROR) << "unknown command=" << static_cast<uint32_t>(command);
      return MakeUnexpected(kUnspecifiedError);
  }
}

}  // namespace

UbiDeviceServer::UbiDeviceServer(
    std::shared_ptr<IUbiDeviceOpsFactory> ubi_device_factory,
    std::chrono::milliseconds io_timeout)
    : ubi_device_factory_(std::move(ubi_device_factory)),
      io_timeout_(io_timeout) {}

Result<Unit, int32_t> UbiDeviceServer::Serve(int32_t listening_fd,
                                             int32_t stop_fd) {
  while (true) {
    std::array<pollfd, 2> poll_fds{
        {{stop_fd, POLLIN, 0}, {listening_fd, POLLIN, 0}}};
    if (poll(poll_fds.data(), poll_fds.size(), -1) < 0) {
      if (errno == EINTR) {
        continue;
      }
      const int32_t error = errno;
      PLOG(ERROR) << "poll failed";
      return MakeUnexpected(error);
    }
    if (poll_fds[0].revents != 0) {
      return Unit{};
    }

    const int32_t raw_fd =
        accept4(listening_fd, nullptr, nullptr, SOCK_CLOEXEC);
    if (raw_fd < 0) {
      if (errno != EINTR && errno != ECONNABORTED) {
        PLOG(ERROR) << "accept failed";
        poll(poll_fds.data(), 1, kAcceptRetryWaitMs);
      }
      continue;
    }
    const FileDescriptor connection(raw_fd);
    HandleConnection(connection.GetValue());
  }
}

void UbiDeviceServer::HandleConnection(int32_t connection_fd) {
  const auto request_deadline = std::chrono::steady_clock::now() + io_timeout_;

  const auto header_bytes =
      ReadExact(connection_fd, sizeof(ubi_device_protocol::RequestHeader),
                request_deadline);
  const auto header =
      header_bytes
          ? ubi_device_protocol::DecodeRequestHeader(header_bytes.value())
          : std::nullopt;
  if (!header.has_value()) {
    LOG(ERROR) << "cannot read a request: "
               << (header_bytes ? "bad size" : ToString(header_bytes.error()));
    return;
  }

  const auto result = ExecuteRequest(connection_fd, *header, request_deadline);

  ubi_device_protocol::Response response{};
  if (result.hasError()) {
    response.is_error = 1;
    response.error_code = result.error();
  }
  if (const auto write_result =
          WriteAll(connection_fd, ubi_device_protocol::EncodeResponse(response),
                   std::chrono::steady_clock::now() + io_timeout_);
      !write_result) {
    LOG(ERROR) << "cannot send the response, command=" << header->command
               << " is_error=" << response.is_error
               << " error_code=" << response.error_code << ": "
               << ToString(write_result.error());
  }
}

IUbiDeviceOps::Result UbiDeviceServer::ExecuteRequest(
    int32_t connection_fd, const ubi_device_protocol::RequestHeader& header,
    Deadline request_deadline) {
  if (header.magic != ubi_device_protocol::kRequestMagic ||
      header.arguments_size > ubi_device_protocol::kMaxArgumentsSize) {
    LOG(ERROR) << "bad request header, magic=" << header.magic
               << " command=" << header.command
               << " arguments_size=" << header.arguments_size;
    return MakeUnexpected(kUnspecifiedError);
  }

  auto arguments =
      ReadExact(connection_fd, header.arguments_size, request_deadline);
  if (!arguments) {
    LOG(ERROR) << "cannot read the arguments of a request, command="
               << header.command << ": " << ToString(arguments.error());
    return MakeUnexpected(kUnspecifiedError);
  }

  // The request may have waited here while another one ran. If its client
  // gave up, nobody expects the operation any more, and it may erase a flash
  // that is in use again by now.
  if (IsClosedByPeer(connection_fd)) {
    LOG(ERROR) << "the client has gone, its request is dropped, command="
               << header.command;
    return MakeUnexpected(kUnspecifiedError);
  }
  return Execute(static_cast<Command>(header.command),
                 std::move(arguments.value()));
}

IUbiDeviceOps::Result UbiDeviceServer::Execute(Command command,
                                               std::string arguments) {
  // An exception fails the request, it must not take the server down: that
  // would detach the UBI device.
  try {
    ArgumentReader reader(std::move(arguments));
    return Dispatch(command, reader);
  } catch (const std::exception& e) {
    LOG(ERROR) << "exception in command=" << static_cast<uint32_t>(command)
               << ": " << e.what();
    return MakeUnexpected(kUnspecifiedError);
  }
}

IUbiDeviceOps::Result UbiDeviceServer::Dispatch(Command command,
                                                ArgumentReader& arguments) {
  if (command == Command::kInit) {
    return Init(arguments);
  }
  if (command == Command::kDestroy) {
    return Destroy(arguments);
  }
  if (!ubi_device_) {
    LOG(ERROR) << "no ubi device was created, command="
               << static_cast<uint32_t>(command);
    return MakeUnexpected(kUnspecifiedError);
  }
  return DoOperation(*ubi_device_, command, arguments);
}

IUbiDeviceOps::Result UbiDeviceServer::Init(ArgumentReader& arguments) {
  const auto mtd_device_name = arguments.ReadString();
  const auto is_to_format_first = arguments.ReadBool();
  if (!mtd_device_name.has_value() || !is_to_format_first.has_value() ||
      !arguments.IsAtEnd()) {
    return MalformedRequest(Command::kInit);
  }

  // The old device goes first: its destructor detaches the MTD device
  ubi_device_.reset();
  auto result = ubi_device_factory_->CreateUbiDevice(*mtd_device_name,
                                                     *is_to_format_first);
  if (!result) {
    LOG(ERROR) << "ubi device failed to be created with error "
               << result.error();
    return MakeUnexpected(result.error());
  }
  ubi_device_ = std::move(result.value());
  LOG(INFO) << "ubi device successfully created";
  return Unit{};
}

IUbiDeviceOps::Result UbiDeviceServer::Destroy(
    const ArgumentReader& arguments) {
  if (!arguments.IsAtEnd()) {
    return MalformedRequest(Command::kDestroy);
  }
  ubi_device_.reset();
  return Unit{};
}

}  // namespace ubi_device_server
