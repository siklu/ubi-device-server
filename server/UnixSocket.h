// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <sys/stat.h>
#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "ScopedHandle.h"
#include "SocketIo.h"
#include "UbiResult.h"

namespace ubi_device_server {

enum class SocketError {
  kTimeout,
  kPeerClosed,
  kSystemError,
};

const char* ToString(SocketError error);

/**
 * @brief Read exactly size bytes, in as many parts as they arrive. Wraps
 * ubi_device_protocol::ReadExact()
 *
 * @param socket_fd - connected stream socket
 * @param size - number of bytes
 * @param deadline - give up at this time
 * @return the bytes
 */
Result<std::string, SocketError> ReadExact(
    int32_t socket_fd, size_t size, ubi_device_protocol::Deadline deadline);

/**
 * @brief Write all the bytes of data. A closed peer is an error, not a SIGPIPE.
 * Wraps ubi_device_protocol::WriteAll()
 */
Result<Unit, SocketError> WriteAll(int32_t socket_fd, std::string_view data,
                                   ubi_device_protocol::Deadline deadline);

/**
 * @brief Tell whether the other end of a connected stream socket has closed it
 */
bool IsClosedByPeer(int32_t socket_fd);

/**
 * @brief A listening Unix stream socket. Its file lives as long as the object
 *
 */
class ListeningSocket {
 public:
  // Only the owner of the server process, root, may connect
  static constexpr mode_t kSocketFileMode = S_IRUSR | S_IWUSR;

  /**
   * @brief Create the socket file and listen on it. A file that a killed server
   * left behind is replaced. A file that a running server listens on is kept:
   * a second server must not take the socket from the first.
   *
   * @param path - path of the socket file
   * @return the socket or errno: EADDRINUSE when a server listens on path
   */
  static Result<ListeningSocket, int32_t> Create(const std::string& path);

  ListeningSocket(ListeningSocket&& other) noexcept;
  ListeningSocket(const ListeningSocket&) = delete;
  ListeningSocket& operator=(ListeningSocket&& other) = delete;
  ListeningSocket& operator=(const ListeningSocket&) = delete;
  ~ListeningSocket();

  [[nodiscard]] int32_t GetFd() const { return fd_.GetValue(); }

 private:
  ListeningSocket(FileDescriptor socket_fd, std::string path);

  FileDescriptor fd_;
  // Empty in an object that was moved from
  std::string path_;
};

}  // namespace ubi_device_server
