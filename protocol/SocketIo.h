// SPDX-License-Identifier: MIT
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 *
 * Socket I/O with a deadline, for both ends of the protocol. The functions
 * return 0 on success and an errno value on failure, so that each side wraps
 * them in its own result type: ETIMEDOUT when the deadline passed, ECONNRESET
 * or EPIPE when the peer closed the connection.
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ubi_device_protocol {

using Deadline = std::chrono::steady_clock::time_point;

/**
 * @brief The time left until the deadline, rounded up to milliseconds. 0 when
 * it has passed.
 */
std::chrono::milliseconds GetTimeLeft(Deadline deadline);

/**
 * @brief Tell whether a failed call is to be made again: it was interrupted,
 * or a non-blocking socket was not ready
 */
bool IsRetryable(int32_t error);

/**
 * @brief Wait until the socket is ready for the poll events. POLLHUP and
 * POLLERR count as ready: the next read or write reports them.
 *
 * @return 0, ETIMEDOUT or the errno of poll()
 */
int32_t WaitReady(int32_t socket_fd, int16_t events, Deadline deadline);

/**
 * @brief Read exactly size bytes, in as many parts as they arrive
 *
 * @param data - gets the bytes
 * @return 0, ETIMEDOUT, ECONNRESET when the peer closed the connection, or the
 * errno of recv()
 */
int32_t ReadExact(int32_t socket_fd, size_t size, Deadline deadline,
                  std::string& data);

/**
 * @brief Write all the bytes of data. A closed peer is an error, not a SIGPIPE
 *
 * @return 0, ETIMEDOUT, EPIPE or ECONNRESET when the peer closed the
 * connection, or the errno of send()
 */
int32_t WriteAll(int32_t socket_fd, std::string_view data, Deadline deadline);

}  // namespace ubi_device_protocol
