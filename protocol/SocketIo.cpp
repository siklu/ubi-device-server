// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#include "SocketIo.h"

#include <poll.h>
#include <sys/socket.h>

#include <algorithm>
#include <cerrno>
#include <iterator>

namespace ubi_device_protocol {

std::chrono::milliseconds GetTimeLeft(Deadline deadline) {
  return std::max(std::chrono::ceil<std::chrono::milliseconds>(
                      deadline - std::chrono::steady_clock::now()),
                  std::chrono::milliseconds{0});
}

bool IsRetryable(int32_t error) {
  return error == EINTR || error == EAGAIN || error == EWOULDBLOCK;
}

int32_t WaitReady(int32_t socket_fd, int16_t events, Deadline deadline) {
  while (true) {
    pollfd poll_fd{socket_fd, events, 0};
    const int32_t ret =
        poll(&poll_fd, 1, static_cast<int32_t>(GetTimeLeft(deadline).count()));
    if (ret > 0) {
      return 0;
    }
    if (ret == 0) {
      return ETIMEDOUT;
    }
    if (errno != EINTR) {
      return errno;
    }
  }
}

int32_t ReadExact(int32_t socket_fd, size_t size, Deadline deadline,
                  std::string& data) {
  data.assign(size, '\0');
  size_t received = 0;
  while (received < size) {
    if (const int32_t error = WaitReady(socket_fd, POLLIN, deadline);
        error != 0) {
      return error;
    }
    const ssize_t ret = recv(
        socket_fd, std::next(data.data(), static_cast<ptrdiff_t>(received)),
        size - received, MSG_DONTWAIT);
    if (ret > 0) {
      received += static_cast<size_t>(ret);
    } else if (ret == 0) {
      return ECONNRESET;
    } else if (!IsRetryable(errno)) {
      return errno;
    } else {
      // Interrupted, or the data is not there yet: wait again
    }
  }
  return 0;
}

int32_t WriteAll(int32_t socket_fd, std::string_view data, Deadline deadline) {
  while (!data.empty()) {
    if (const int32_t error = WaitReady(socket_fd, POLLOUT, deadline);
        error != 0) {
      return error;
    }
    const ssize_t ret =
        send(socket_fd, data.data(), data.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
    if (ret >= 0) {
      data.remove_prefix(static_cast<size_t>(ret));
    } else if (!IsRetryable(errno)) {
      return errno;
    } else {
      // Interrupted, or the buffer is full again: wait again
    }
  }
  return 0;
}

}  // namespace ubi_device_protocol
