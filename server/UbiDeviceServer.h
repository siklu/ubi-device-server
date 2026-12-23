// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

#include "ArgumentReader.h"
#include "IUbiDeviceOps.h"
#include "IUbiDeviceOpsFactory.h"
#include "UbiDeviceProtocol.h"
#include "UbiResult.h"

namespace ubi_device_server {

/**
 * @brief Does the UBI operations that clients ask for over a Unix socket. The
 * protocol is described in UbiDeviceProtocol.h
 *
 * One thread, one connection at a time: the operations work on one flash, so
 * there is nothing to gain from doing two of them together.
 */
class UbiDeviceServer {
 public:
  // How long a connected client may take to send its request, or to take the
  // response. A client sends the request at once, so only a broken client gets
  // here, and it must not keep the server from the next one.
  static constexpr std::chrono::milliseconds kDefaultIoTimeout{5000};

  explicit UbiDeviceServer(
      std::shared_ptr<IUbiDeviceOpsFactory> ubi_device_factory,
      std::chrono::milliseconds io_timeout = kDefaultIoTimeout);

  /**
   * @brief Serve connections one after another until stop_fd is readable. The
   * operation that runs at that moment is finished first.
   *
   * @param listening_fd - listening Unix stream socket
   * @param stop_fd - tells the server to stop
   * @return errno if the server cannot wait for connections
   */
  Result<Unit, int32_t> Serve(int32_t listening_fd, int32_t stop_fd);

  /**
   * @brief Read one request from a connected socket, do it and send the
   * response
   */
  void HandleConnection(int32_t connection_fd);

 private:
  using ArgumentReader = ubi_device_protocol::ArgumentReader;
  using Command = ubi_device_protocol::Command;
  using Deadline = std::chrono::steady_clock::time_point;

  // Check the header, read the arguments and do the request
  IUbiDeviceOps::Result ExecuteRequest(
      int32_t connection_fd, const ubi_device_protocol::RequestHeader& header,
      Deadline request_deadline);
  IUbiDeviceOps::Result Execute(Command command, std::string arguments);
  IUbiDeviceOps::Result Dispatch(Command command, ArgumentReader& arguments);
  IUbiDeviceOps::Result Init(ArgumentReader& arguments);
  IUbiDeviceOps::Result Destroy(const ArgumentReader& arguments);

  std::shared_ptr<IUbiDeviceOpsFactory> ubi_device_factory_;
  std::chrono::milliseconds io_timeout_;
  // Empty before kInit and after kDestroy
  std::shared_ptr<IUbiDeviceOps> ubi_device_;
};

}  // namespace ubi_device_server
