// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <glog/logging.h>
#include <sys/signalfd.h>
#include <systemd/sd-daemon.h>

#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <string>

#include "MtdTable.h"
#include "ScopedHandle.h"
#include "UbiDeviceFactory.h"
#include "UbiDeviceProtocol.h"
#include "UbiDeviceServer.h"
#include "UnixSocket.h"

namespace {

// The stop signals are read from a descriptor between two requests, so they
// never interrupt an operation on the flash.
std::optional<ubi_device_server::FileDescriptor> BlockStopSignals() {
  sigset_t stop_signals;
  sigemptyset(&stop_signals);
  sigaddset(&stop_signals, SIGTERM);
  sigaddset(&stop_signals, SIGINT);
  if (sigprocmask(SIG_BLOCK, &stop_signals, nullptr) != 0) {
    PLOG(ERROR) << "cannot block the stop signals";
    return std::nullopt;
  }
  const int32_t raw_stop_fd = signalfd(-1, &stop_signals, SFD_CLOEXEC);
  if (raw_stop_fd < 0) {
    PLOG(ERROR) << "signalfd failed";
    return std::nullopt;
  }
  return ubi_device_server::FileDescriptor(raw_stop_fd);
}

}  // namespace

int main(int /*argc*/, char* argv[]) {
  using ubi_device_protocol::kSocketPath;

  FLAGS_logtostderr = true;
  google::InitGoogleLogging(*argv);
  google::InstallFailureSignalHandler();

  const auto stop_fd = BlockStopSignals();
  if (!stop_fd.has_value()) {
    return EXIT_FAILURE;
  }

  ubi_device_server::UbiDeviceServer server(
      std::make_shared<ubi_device_server::UbiDeviceFactory>(
          std::make_shared<ubi_device_server::MtdTable>()));

  const auto listening_socket =
      ubi_device_server::ListeningSocket::Create(std::string(kSocketPath));
  if (!listening_socket) {
    LOG(ERROR) << "cannot listen on " << kSocketPath;
    return EXIT_FAILURE;
  }
  // The unit is Type=notify: the units ordered after it start once the socket
  // listens.
  // Without NOTIFY_SOCKET (not started by systemd) this does nothing.
  if (const int32_t ret = sd_notify(0, "READY=1"); ret < 0) {
    LOG(ERROR) << "cannot notify systemd: " << std::strerror(-ret);
    return EXIT_FAILURE;
  }

  LOG(INFO) << "server: starts";
  if (!server.Serve(listening_socket.value().GetFd(), stop_fd->GetValue())) {
    return EXIT_FAILURE;
  }
  LOG(INFO) << "server stopped gracefully";
  return EXIT_SUCCESS;
}
