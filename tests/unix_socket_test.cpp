// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gtest/gtest.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "RunTest.h"
#include "ScopedHandle.h"
#include "SocketIo.h"
#include "UnixSocket.h"

using std::chrono::steady_clock;
using ubi_device_protocol::GetTimeLeft;
using ubi_device_server::FileDescriptor;
using ubi_device_server::ListeningSocket;
using ubi_device_server::ReadExact;
using ubi_device_server::SocketError;
using ubi_device_server::WriteAll;

namespace {

constexpr std::chrono::seconds kLongTimeout{30};
constexpr std::chrono::milliseconds kShortTimeout{50};
constexpr std::chrono::milliseconds kPause{5};
constexpr int32_t kSignals = 5;
// sockaddr_un takes 107 characters and the null
constexpr size_t kTooLongPath = 108;
constexpr std::string_view kMessage{"0123456789"};
// The buffer size the tests ask for. The kernel doubles it and keeps it above
// its minimum (socket(7)), so the sizes it really gives come from getsockopt().
// A default size would not do: it is net.core.wmem_default, which a system may
// set to megabytes.
constexpr int32_t kRequestedBufferSize = 4096;
// A large message is this many times all the buffers of the connection
// together, so that it never fits in them
constexpr size_t kLargeMessageToBuffers = 4;

// Make the send and receive buffers of a socket small. Returns their sizes
// together, or 0 if the socket refused.
size_t ShrinkBuffers(int32_t socket_fd) {
  size_t buffers_size = 0;
  for (const int32_t option : {SO_SNDBUF, SO_RCVBUF}) {
    int32_t buffer_size = 0;
    if (socklen_t option_size = sizeof(buffer_size);
        setsockopt(socket_fd, SOL_SOCKET, option, &kRequestedBufferSize,
                   sizeof(kRequestedBufferSize)) != 0 ||
        getsockopt(socket_fd, SOL_SOCKET, option, &buffer_size, &option_size) !=
            0 ||
        buffer_size <= 0) {
      return 0;
    }
    buffers_size += static_cast<size_t>(buffer_size);
  }
  return buffers_size;
}

void SignalHandler(int32_t /*signal*/) {
  // Only interrupts the system call that the thread waits in
}

// The threads below play the other process of the connection
class UnixSocketTest : public testing::Test {
 public:
  void SetUp() override {
    std::array<int32_t, 2> fds{};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds.data()), 0);
    near_.emplace(fds[0]);
    far_.emplace(fds[1]);
    const size_t near_buffers_size = ShrinkBuffers(fds[0]);
    const size_t far_buffers_size = ShrinkBuffers(fds[1]);
    ASSERT_GT(near_buffers_size, 0U);
    ASSERT_GT(far_buffers_size, 0U);
    large_message_size_ =
        kLargeMessageToBuffers * (near_buffers_size + far_buffers_size);
    path_ = testing::TempDir() + "unix_socket_test.sock";
  }

  void TearDown() override { std::filesystem::remove(path_); }

  std::optional<FileDescriptor> near_;
  std::optional<FileDescriptor> far_;
  std::string path_;
  // Does not fit in the socket buffers, which SetUp() makes small
  size_t large_message_size_ = 0;
};

}  // namespace

TEST_F(UnixSocketTest, ReadExact__data_arrives_byte_by_byte) {
  RunTest(
      "ReadExact returns all the bytes when they arrive one at a time",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        std::thread peer([&] {
          for (const char byte : kMessage) {
            ASSERT_EQ(send(far_->GetValue(), &byte, 1, 0), 1);
            std::this_thread::sleep_for(kPause);
          }
        });
        const auto result = ReadExact(near_->GetValue(), kMessage.size(),
                                      steady_clock::now() + kLongTimeout);
        peer.join();
        ASSERT_FALSE(result.hasError());
        EXPECT_EQ(result.value(), kMessage);
      });
}

TEST_F(UnixSocketTest, ReadExact__interrupted_by_signals) {
  struct sigaction old_action {};
  RunTest(
      "ReadExact goes on after a signal interrupts it (EINTR)",
      [&] {
        // Without SA_RESTART. poll() is never restarted anyway.
        struct sigaction action {};
        action.sa_handler = &SignalHandler;
        ASSERT_EQ(sigaction(SIGUSR1, &action, &old_action), 0);
      },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        std::thread peer([&, reader = pthread_self()] {
          for (int32_t i = 0; i < kSignals; ++i) {
            std::this_thread::sleep_for(kPause);
            ASSERT_EQ(pthread_kill(reader, SIGUSR1), 0);
          }
          ASSERT_EQ(send(far_->GetValue(), kMessage.data(), kMessage.size(), 0),
                    static_cast<ssize_t>(kMessage.size()));
        });
        const auto result = ReadExact(near_->GetValue(), kMessage.size(),
                                      steady_clock::now() + kLongTimeout);
        peer.join();
        ASSERT_EQ(sigaction(SIGUSR1, &old_action, nullptr), 0);
        ASSERT_FALSE(result.hasError());
        EXPECT_EQ(result.value(), kMessage);
      });
}

TEST_F(UnixSocketTest, ReadExact__peer_closes_mid_message) {
  RunTest(
      "ReadExact fails with kPeerClosed when the peer closes after a part of "
      "the message",
      [&] {
        ASSERT_EQ(send(far_->GetValue(), "012", 3, 0), 3);
        far_.reset();
      },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        const auto result = ReadExact(near_->GetValue(), kMessage.size(),
                                      steady_clock::now() + kLongTimeout);
        ASSERT_TRUE(result.hasError());
        EXPECT_EQ(result.error(), SocketError::kPeerClosed);
      });
}

TEST_F(UnixSocketTest, ReadExact__peer_is_silent) {
  RunTest(
      "ReadExact fails with kTimeout when the rest of the message does not "
      "come before the deadline",
      [&] { ASSERT_EQ(send(far_->GetValue(), "012", 3, 0), 3); },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        const auto result = ReadExact(near_->GetValue(), kMessage.size(),
                                      steady_clock::now() + kShortTimeout);
        ASSERT_TRUE(result.hasError());
        EXPECT_EQ(result.error(), SocketError::kTimeout);
      });
}

TEST_F(UnixSocketTest, ReadExact__deadline_has_passed) {
  RunTest(
      "ReadExact fails with kTimeout at once when the deadline has passed "
      "already, and does not wait for the peer",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        EXPECT_EQ(GetTimeLeft(steady_clock::now() - kLongTimeout).count(), 0);
        // A wait without end would see the peer close instead
        std::thread peer([&] {
          std::this_thread::sleep_for(kLongTimeout / kSignals);
          far_.reset();
        });
        const auto result = ReadExact(near_->GetValue(), kMessage.size(),
                                      steady_clock::now() - kShortTimeout);
        peer.join();
        ASSERT_TRUE(result.hasError());
        EXPECT_EQ(result.error(), SocketError::kTimeout);
      });
}

TEST_F(UnixSocketTest, WriteAll__more_than_the_socket_buffer) {
  std::string sent;
  RunTest(
      "WriteAll sends a message in parts when the socket buffers are smaller "
      "than the message",
      [&] {
        sent.resize(large_message_size_);
        std::iota(sent.begin(), sent.end(), '\0');
      },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        std::thread peer([&] {
          const auto received = ReadExact(far_->GetValue(), sent.size(),
                                          steady_clock::now() + kLongTimeout);
          ASSERT_FALSE(received.hasError());
          EXPECT_TRUE(received.value() == sent);
        });
        const auto result = WriteAll(near_->GetValue(), sent,
                                     steady_clock::now() + kLongTimeout);
        peer.join();
        EXPECT_FALSE(result.hasError());
      });
}

TEST_F(UnixSocketTest, WriteAll__peer_does_not_read) {
  std::string sent;
  RunTest(
      "WriteAll fails with kTimeout at the deadline when the peer does not "
      "read and the message does not fit in the socket buffers",
      [&] { sent.resize(large_message_size_); },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        // A WriteAll that ignores its deadline must fail the test, not hang
        // it: after kLongTimeout the far end is shut down, and WriteAll ends
        // with kPeerClosed.
        std::promise<void> returned;
        std::thread watchdog([&, returned_future = returned.get_future()] {
          if (returned_future.wait_for(kLongTimeout) ==
              std::future_status::timeout) {
            shutdown(far_->GetValue(), SHUT_RDWR);
          }
        });
        const auto start = steady_clock::now();
        const auto result =
            WriteAll(near_->GetValue(), sent, start + kShortTimeout);
        const auto elapsed = steady_clock::now() - start;
        returned.set_value();
        watchdog.join();
        ASSERT_TRUE(result.hasError());
        EXPECT_EQ(result.error(), SocketError::kTimeout);
        EXPECT_GE(elapsed, kShortTimeout);
      });
}

TEST_F(UnixSocketTest, WriteAll__peer_closed) {
  RunTest(
      "WriteAll fails with kPeerClosed, without a SIGPIPE, when the peer has "
      "closed the connection",
      [&] { far_.reset(); }, [] { /* expectations: no mocks are involved */ },
      [&] {
        const auto result = WriteAll(near_->GetValue(), kMessage,
                                     steady_clock::now() + kLongTimeout);
        ASSERT_TRUE(result.hasError());
        EXPECT_EQ(result.error(), SocketError::kPeerClosed);
      });
}

TEST_F(UnixSocketTest, ListeningSocket__file_mode_and_lifetime) {
  RunTest(
      "ListeningSocket::Create replaces a file left by a killed server, gives "
      "access to the owner only, and the destructor removes the file",
      [&] { std::ofstream(path_) << "stale"; },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        {
          const auto listening_socket = ListeningSocket::Create(path_);
          ASSERT_FALSE(listening_socket.hasError());
          struct stat file_stat {};
          ASSERT_EQ(stat(path_.c_str(), &file_stat), 0);
          EXPECT_TRUE(S_ISSOCK(file_stat.st_mode));
          EXPECT_EQ(file_stat.st_mode & ALLPERMS, mode_t{S_IRUSR | S_IWUSR});
        }
        EXPECT_FALSE(std::filesystem::exists(path_));
      });
}

TEST_F(UnixSocketTest, ListeningSocket__file_of_a_running_server) {
  RunTest(
      "ListeningSocket::Create fails with EADDRINUSE, and keeps the file, "
      "when a server listens on it: a second server must not take the socket",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [&] {
        const auto running = ListeningSocket::Create(path_);
        ASSERT_FALSE(running.hasError());

        const auto second = ListeningSocket::Create(path_);
        ASSERT_TRUE(second.hasError());
        EXPECT_EQ(second.error(), EADDRINUSE);

        // A client still reaches the running server
        const FileDescriptor client(socket(AF_UNIX, SOCK_STREAM, 0));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        path_.copy(address.sun_path, sizeof(address.sun_path) - 1);
        EXPECT_EQ(connect(client.GetValue(),
                          static_cast<const sockaddr*>(
                              static_cast<const void*>(&address)),
                          sizeof(address)),
                  0);
      });
}

TEST_F(UnixSocketTest, ListeningSocket__bad_path) {
  RunTest(
      "ListeningSocket::Create fails for a path that does not fit sockaddr_un "
      "and for a directory that does not exist",
      [] { /* setup: nothing to prepare */ },
      [] { /* expectations: no mocks are involved */ },
      [] {
        const auto too_long =
            ListeningSocket::Create(std::string(kTooLongPath, 'a'));
        ASSERT_TRUE(too_long.hasError());
        EXPECT_EQ(too_long.error(), ENAMETOOLONG);

        const auto no_directory =
            ListeningSocket::Create("/no-such-directory/server.sock");
        ASSERT_TRUE(no_directory.hasError());
        EXPECT_EQ(no_directory.error(), ENOENT);
      });
}
