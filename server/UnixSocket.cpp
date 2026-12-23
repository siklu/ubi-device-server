// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#include "UnixSocket.h"

#include <glog/logging.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <utility>

namespace ubi_device_server {

using ubi_device_protocol::Deadline;

namespace {

// Connections that wait while an operation runs. The server has one client.
constexpr int32_t kListenBacklog = 16;

// The socket error of an errno value from SocketIo.h, logged
SocketError ToSocketError(int32_t error, const char* operation) {
  if (error == ETIMEDOUT) {
    return SocketError::kTimeout;
  }
  if (error == ECONNRESET || error == EPIPE) {
    return SocketError::kPeerClosed;
  }
  LOG(ERROR) << operation << " failed: " << std::strerror(error);
  return SocketError::kSystemError;
}

// Tell whether a server listens on the socket file at address. A file that a
// killed server left behind refuses the connection.
bool IsListenedTo(const sockaddr_un& address) {
  const int32_t raw_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (raw_fd < 0) {
    PLOG(WARNING) << "socket failed, the socket file is taken as stale";
    return false;
  }
  const FileDescriptor probe(raw_fd);
  return connect(
             raw_fd,
             static_cast<const sockaddr*>(static_cast<const void*>(&address)),
             sizeof(address)) == 0;
}

// A socket bound to a new file at path. A file that a killed server left behind
// is replaced; one that a running server listens on is not.
Result<FileDescriptor, int32_t> CreateSocketFile(const std::string& path,
                                                 const sockaddr_un& address) {
  const int32_t raw_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (raw_fd < 0) {
    const int32_t error = errno;
    PLOG(ERROR) << "socket failed";
    return MakeUnexpected(error);
  }
  FileDescriptor socket_fd(raw_fd);

  // bind() creates the file with the mode of the socket, so no other user can
  // connect at any moment. A chmod() after bind() would leave a gap.
  if (fchmod(raw_fd, ListeningSocket::kSocketFileMode) != 0) {
    const int32_t error = errno;
    PLOG(ERROR) << "fchmod failed on the socket " << path;
    return MakeUnexpected(error);
  }

  if (IsListenedTo(address)) {
    LOG(ERROR) << "another server listens on " << path;
    return MakeUnexpected(EADDRINUSE);
  }
  if (unlink(path.c_str()) != 0 && errno != ENOENT) {
    const int32_t error = errno;
    PLOG(ERROR) << "cannot remove the old socket file " << path;
    return MakeUnexpected(error);
  }

  if (bind(raw_fd,
           static_cast<const sockaddr*>(static_cast<const void*>(&address)),
           sizeof(address)) != 0) {
    const int32_t error = errno;
    PLOG(ERROR) << "bind failed on " << path;
    return MakeUnexpected(error);
  }
  return socket_fd;
}

}  // namespace

const char* ToString(SocketError error) {
  switch (error) {
    case SocketError::kTimeout:
      return "timeout";
    case SocketError::kPeerClosed:
      return "closed by the peer";
    case SocketError::kSystemError:
      return "system error";
  }
  return "unknown";
}

Result<std::string, SocketError> ReadExact(int32_t socket_fd, size_t size,
                                           Deadline deadline) {
  std::string data;
  if (const int32_t error =
          ubi_device_protocol::ReadExact(socket_fd, size, deadline, data);
      error != 0) {
    return MakeUnexpected(ToSocketError(error, "read"));
  }
  return data;
}

Result<Unit, SocketError> WriteAll(int32_t socket_fd, std::string_view data,
                                   Deadline deadline) {
  if (const int32_t error =
          ubi_device_protocol::WriteAll(socket_fd, data, deadline);
      error != 0) {
    return MakeUnexpected(ToSocketError(error, "write"));
  }
  return Unit{};
}

bool IsClosedByPeer(int32_t socket_fd) {
  char byte = 0;
  const ssize_t ret =
      recv(socket_fd, &byte, sizeof(byte), MSG_PEEK | MSG_DONTWAIT);
  return ret == 0 || (ret < 0 && errno == ECONNRESET);
}

ListeningSocket::ListeningSocket(FileDescriptor socket_fd, std::string path)
    : fd_(std::move(socket_fd)), path_(std::move(path)) {}

ListeningSocket::ListeningSocket(ListeningSocket&& other) noexcept
    : fd_(std::move(other.fd_)), path_(std::exchange(other.path_, {})) {}

ListeningSocket::~ListeningSocket() {
  if (!path_.empty() && unlink(path_.c_str()) != 0) {
    PLOG(WARNING) << "cannot remove the socket file " << path_;
  }
}

Result<ListeningSocket, int32_t> ListeningSocket::Create(
    const std::string& path) {
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  if (path.empty() || path.size() >= sizeof(address.sun_path)) {
    LOG(ERROR) << "bad length of the socket path " << path;
    return MakeUnexpected(ENAMETOOLONG);
  }
  std::memcpy(address.sun_path, path.data(), path.size());

  auto socket_fd = CreateSocketFile(path, address);
  if (!socket_fd) {
    return MakeUnexpected(socket_fd.error());
  }
  const int32_t raw_fd = socket_fd.value().GetValue();
  // From here on the file is ours to remove
  ListeningSocket listening_socket(std::move(socket_fd.value()), path);

  if (listen(raw_fd, kListenBacklog) != 0) {
    const int32_t error = errno;
    PLOG(ERROR) << "listen failed on " << path;
    return MakeUnexpected(error);
  }
  return listening_socket;
}

}  // namespace ubi_device_server
