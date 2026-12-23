// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "ArgumentWriter.h"
#include "RunTest.h"
#include "ScopedHandle.h"
#include "UbiDeviceOpsMock.h"
#include "UbiDeviceProtocol.h"
#include "UbiDeviceServer.h"
#include "UnixSocket.h"

using testing::_;
using testing::InSequence;
using testing::NiceMock;
using testing::Return;
using testing::StrictMock;
using ubi_device_protocol::ArgumentWriter;
using ubi_device_protocol::Command;
using ubi_device_protocol::ErrorCode;
using ubi_device_protocol::kUnspecifiedError;
using ubi_device_server::FileDescriptor;
using ubi_device_server::ListeningSocket;
using ubi_device_server::MakeUnexpected;
using ubi_device_server::UbiDeviceServer;
using ubi_device_server::Unit;

namespace {

constexpr std::chrono::milliseconds kIoTimeout{200};
constexpr std::chrono::milliseconds kPause{2};

struct Answer {
  bool is_error;
  int32_t error_code;

  friend bool operator==(const Answer& left, const Answer& right) {
    return left.is_error == right.is_error &&
           left.error_code == right.error_code;
  }

  friend std::ostream& operator<<(std::ostream& out, const Answer& answer) {
    return out << "{is_error=" << answer.is_error
               << " error_code=" << answer.error_code << "}";
  }
};

constexpr Answer kPassed{false, 0};
constexpr Answer kUnspecifiedFailure{true, kUnspecifiedError};

std::string MakeRequest(uint32_t command, const std::string& arguments,
                        uint32_t magic = ubi_device_protocol::kRequestMagic) {
  ubi_device_protocol::RequestHeader header{};
  header.magic = magic;
  header.command = command;
  header.arguments_size = static_cast<uint32_t>(arguments.size());
  return ubi_device_protocol::EncodeRequestHeader(header) + arguments;
}

std::string MakeRequest(Command command, const ArgumentWriter& arguments = {}) {
  return MakeRequest(static_cast<uint32_t>(command), arguments.GetArguments());
}

// One request through the socket file at path, as a client process makes it.
// Nothing if the server closed the connection without a response.
std::optional<Answer> RequestThroughFile(const std::string& path,
                                         const std::string& request) {
  const FileDescriptor client(socket(AF_UNIX, SOCK_STREAM, 0));
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  path.copy(address.sun_path, sizeof(address.sun_path) - 1);
  if (connect(client.GetValue(),
              static_cast<const sockaddr*>(static_cast<const void*>(&address)),
              sizeof(address)) != 0 ||
      send(client.GetValue(), request.data(), request.size(), 0) !=
          static_cast<ssize_t>(request.size())) {
    return std::nullopt;
  }
  std::array<char, sizeof(ubi_device_protocol::Response)> bytes{};
  const ssize_t size =
      recv(client.GetValue(), bytes.data(), bytes.size(), MSG_WAITALL);
  const auto response = ubi_device_protocol::DecodeResponse(
      std::string_view(bytes.data(), size < 0 ? 0 : static_cast<size_t>(size)));
  if (!response.has_value()) {
    return std::nullopt;
  }
  return Answer{response->is_error != 0, response->error_code};
}

// Sends raw bytes to the server, as a client of any quality could
class UbiDeviceServerTest : public testing::Test {
 public:
  void SetUp() override {
    factory_mock_ = std::make_shared<NiceMock<UbiDeviceOpsFactoryMock>>();
    device_mock_ = std::make_shared<StrictMock<UbiDeviceOpsMock>>();
    ON_CALL(*factory_mock_, CreateUbiDevice)
        .WillByDefault(Return(UbiDeviceOpsFactoryMock::CreateResult(
            std::shared_ptr<ubi_device_server::IUbiDeviceOps>(device_mock_))));
    server_ = std::make_unique<UbiDeviceServer>(factory_mock_, kIoTimeout);
    Connect();
  }

  void Connect() {
    std::array<int32_t, 2> fds{};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds.data()), 0);
    client_.emplace(fds[0]);
    server_end_.emplace(fds[1]);
  }

  void Send(std::string_view bytes) {
    ASSERT_EQ(send(client_->GetValue(), bytes.data(), bytes.size(), 0),
              static_cast<ssize_t>(bytes.size()));
  }

  // Nothing if the server closed the connection without a response
  std::optional<Answer> ReadAnswer() {
    std::array<char, sizeof(ubi_device_protocol::Response)> bytes{};
    const ssize_t size =
        recv(client_->GetValue(), bytes.data(), bytes.size(), MSG_WAITALL);
    const auto response = ubi_device_protocol::DecodeResponse(std::string_view(
        bytes.data(), size < 0 ? 0 : static_cast<size_t>(size)));
    if (!response.has_value()) {
      return std::nullopt;
    }
    return Answer{response->is_error != 0, response->error_code};
  }

  std::optional<Answer> Handle() {
    server_->HandleConnection(server_end_->GetValue());
    server_end_.reset();
    return ReadAnswer();
  }

  std::optional<Answer> Request(const std::string& bytes) {
    Connect();
    Send(bytes);
    return Handle();
  }

  void CreateDevice() {
    ASSERT_EQ(Request(MakeRequest(
                  Command::kInit,
                  ArgumentWriter().AddString("second_bank").AddBool(false))),
              kPassed);
  }

  // The factory is called in the setup of most tests: a nice mock, its
  // expectations still count. The UBI operations are what the tests check: a
  // strict mock, every call must be expected.
  std::shared_ptr<NiceMock<UbiDeviceOpsFactoryMock>> factory_mock_;
  std::shared_ptr<StrictMock<UbiDeviceOpsMock>> device_mock_;
  std::unique_ptr<UbiDeviceServer> server_;
  std::optional<FileDescriptor> client_;
  std::optional<FileDescriptor> server_end_;
};

}  // namespace

TEST_F(UbiDeviceServerTest, HandleConnection__request_arrives_byte_by_byte) {
  RunTest(
      "HandleConnection does a request that arrives one byte at a time",
      [&] { CreateDevice(); },
      [&] {
        EXPECT_CALL(*device_mock_, MakeVolume("rootfs", 180))
            .WillOnce(Return(Unit{}));
      },
      [&] {
        Connect();
        std::thread peer([&] {
          for (const char byte : MakeRequest(
                   Command::kMakeVolume,
                   ArgumentWriter().AddString("rootfs").AddInt64(180))) {
            Send(std::string(1, byte));
            std::this_thread::sleep_for(kPause);
          }
        });
        server_->HandleConnection(server_end_->GetValue());
        peer.join();
        EXPECT_EQ(ReadAnswer(), kPassed);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__error_codes_reach_the_client) {
  RunTest(
      "HandleConnection sends the error code of a failed operation unchanged. "
      "Code 0 is an error too, and it must not look like a success",
      [&] { CreateDevice(); },
      [&] {
        EXPECT_CALL(*device_mock_, Format())
            .WillOnce(Return(MakeUnexpected(
                static_cast<int32_t>(ErrorCode::kNotAnUbiDeviceNodeError))))
            .WillOnce(Return(MakeUnexpected(static_cast<int32_t>(
                ErrorCode::kUnmountVolumeUmountFailedError))))
            .WillOnce(
                Return(MakeUnexpected(std::numeric_limits<int32_t>::min())));
      },
      [&] {
        EXPECT_EQ(Request(MakeRequest(Command::kFormat)), (Answer{true, 0}));
        EXPECT_EQ(
            Request(MakeRequest(Command::kFormat)),
            (Answer{true, static_cast<int32_t>(
                              ErrorCode::kUnmountVolumeUmountFailedError)}));
        EXPECT_EQ(Request(MakeRequest(Command::kFormat)),
                  (Answer{true, std::numeric_limits<int32_t>::min()}));
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__exception_in_an_operation) {
  RunTest(
      "HandleConnection answers with kUnspecifiedError when an operation "
      "throws, and goes on serving",
      [&] { CreateDevice(); },
      [&] {
        EXPECT_CALL(*device_mock_, Attach())
            .WillOnce(testing::Throw(std::runtime_error("test")))
            .WillOnce(Return(Unit{}));
      },
      [&] {
        EXPECT_EQ(Request(MakeRequest(Command::kAttach)), kUnspecifiedFailure);
        EXPECT_EQ(Request(MakeRequest(Command::kAttach)), kPassed);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__no_device) {
  RunTest(
      "HandleConnection answers with kUnspecifiedError to an operation before "
      "kInit and after kDestroy",
      [] { /* setup: nothing to prepare */ },
      [&] {
        EXPECT_CALL(*factory_mock_, CreateUbiDevice("second_bank", false));
      },
      [&] {
        EXPECT_EQ(Request(MakeRequest(Command::kDetach)), kUnspecifiedFailure);
        CreateDevice();
        EXPECT_EQ(Request(MakeRequest(Command::kDestroy)), kPassed);
        EXPECT_EQ(Request(MakeRequest(Command::kDetach)), kUnspecifiedFailure);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__failed_init_drops_the_device) {
  constexpr int32_t kInitError = 11;
  RunTest(
      "HandleConnection sends the error code of a failed kInit. The device of "
      "the kInit before it is gone by then",
      [&] { CreateDevice(); },
      [&] {
        EXPECT_CALL(*factory_mock_, CreateUbiDevice("first_bank", true))
            .WillOnce(Return(UbiDeviceOpsFactoryMock::CreateResult(
                MakeUnexpected(kInitError))));
      },
      [&] {
        EXPECT_EQ(Request(MakeRequest(
                      Command::kInit,
                      ArgumentWriter().AddString("first_bank").AddBool(true))),
                  (Answer{true, kInitError}));
        EXPECT_EQ(Request(MakeRequest(Command::kFormat)), kUnspecifiedFailure);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__bad_requests) {
  RunTest(
      "HandleConnection answers with kUnspecifiedError, and calls no "
      "operation, for a wrong magic, an unknown command, arguments that are "
      "missing, extra or out of range",
      [&] { CreateDevice(); },
      [] { /* expectations: no mock call is expected */ },
      [&] {
        const auto format = static_cast<uint32_t>(Command::kFormat);
        EXPECT_EQ(Request(MakeRequest(format, "", 0)), kUnspecifiedFailure);
        EXPECT_EQ(Request(MakeRequest(0, "")), kUnspecifiedFailure);
        EXPECT_EQ(Request(MakeRequest(1000, "")), kUnspecifiedFailure);
        EXPECT_EQ(Request(MakeRequest(format, "x")), kUnspecifiedFailure);
        EXPECT_EQ(Request(MakeRequest(Command::kMakeVolume,
                                      ArgumentWriter().AddString("rootfs"))),
                  kUnspecifiedFailure);
        for (const int64_t size :
             {int64_t{-1}, int64_t{std::numeric_limits<uint32_t>::max()} + 1}) {
          EXPECT_EQ(Request(MakeRequest(
                        Command::kMakeVolume,
                        ArgumentWriter().AddString("rootfs").AddInt64(size))),
                    kUnspecifiedFailure);
        }
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__too_long_arguments) {
  // The longest string that still fits, next to its length field
  const std::string longest(
      ubi_device_protocol::kMaxArgumentsSize - sizeof(uint32_t), 'a');

  RunTest(
      "HandleConnection does a request with arguments of kMaxArgumentsSize, "
      "and refuses one that is a byte longer though it is well-formed",
      [&] { CreateDevice(); },
      [&] {
        EXPECT_CALL(*device_mock_, UnmountVolume(_)).Times(0);
        EXPECT_CALL(*device_mock_,
                    UnmountVolume(std::filesystem::path(longest)))
            .WillOnce(Return(Unit{}));
      },
      [&] {
        EXPECT_EQ(Request(MakeRequest(Command::kUnmountVolume,
                                      ArgumentWriter().AddString(longest))),
                  kPassed);
        EXPECT_EQ(
            Request(MakeRequest(Command::kUnmountVolume,
                                ArgumentWriter().AddString(longest + 'a'))),
            kUnspecifiedFailure);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__announced_size_is_huge) {
  RunTest(
      "HandleConnection refuses the largest size that a header can announce",
      [&] { CreateDevice(); },
      [] { /* expectations: no mock call is expected */ },
      [&] {
        ubi_device_protocol::RequestHeader header{};
        header.magic = ubi_device_protocol::kRequestMagic;
        header.command = static_cast<uint32_t>(Command::kFormat);
        header.arguments_size = std::numeric_limits<uint32_t>::max();
        std::string request(sizeof(header), '\0');
        std::memcpy(request.data(), &header, sizeof(header));
        EXPECT_EQ(Request(request), kUnspecifiedFailure);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__client_closes_mid_message) {
  RunTest(
      "HandleConnection returns, and calls no operation, when the client "
      "closes in the middle of the header or of the arguments",
      [&] { CreateDevice(); },
      [] { /* expectations: no mock call is expected */ },
      [&] {
        const auto request =
            MakeRequest(Command::kUnmountVolume,
                        ArgumentWriter().AddString("/mnt/not_running_bank"));
        for (const size_t size : {size_t{5}, request.size() - 1}) {
          Connect();
          Send(std::string_view(request).substr(0, size));
          client_.reset();
          server_->HandleConnection(server_end_->GetValue());
        }
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__silent_client) {
  RunTest(
      "HandleConnection gives up after the timeout when the client does not "
      "send the rest of its request",
      [&] { CreateDevice(); },
      [] { /* expectations: no mock call is expected */ },
      [&] {
        EXPECT_EQ(Request(MakeRequest(Command::kFormat).substr(0, 5)),
                  std::nullopt);
      });
}

TEST_F(UbiDeviceServerTest, HandleConnection__client_gave_up) {
  RunTest(
      "HandleConnection does not do a complete request whose client has closed "
      "the connection already",
      [&] { CreateDevice(); },
      [] { /* expectations: no mock call is expected */ },
      [&] {
        Connect();
        Send(MakeRequest(Command::kFormat));
        client_.reset();
        server_->HandleConnection(server_end_->GetValue());
      });
}

TEST_F(UbiDeviceServerTest, Serve__every_operation_through_the_socket_file) {
  const std::string path = testing::TempDir() + "ubi_device_server_test." +
                           std::to_string(getpid()) + ".sock";
  // Every number differs from the others, so that two arguments that are
  // swapped on the way do not pass
  constexpr int64_t kVolumeSize = 180;
  constexpr int64_t kSkipBytes = 1536;
  constexpr int64_t kImageSize = 77;

  RunTest(
      "Serve takes connections on the listening socket one after another, "
      "gives every operation its arguments in order, and returns when stop_fd "
      "becomes readable",
      [] { /* setup: the server starts in the scenario */ },
      [&] {
        InSequence sequence;
        EXPECT_CALL(*factory_mock_, CreateUbiDevice("second_bank", true));
        EXPECT_CALL(*device_mock_, MakeVolume("rootfs", kVolumeSize))
            .WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_, RemoveVolume("rootfs", true))
            .WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_, UpdateVolume("rootfs", "/tmp/image.tar",
                                                kSkipBytes, kImageSize))
            .WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_,
                    MountVolume("rootfs", std::filesystem::path("/mnt/bank")))
            .WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_,
                    UnmountVolume(std::filesystem::path("/mnt/bank")))
            .WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_, Format()).WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_, Attach()).WillOnce(Return(Unit{}));
        EXPECT_CALL(*device_mock_, Detach()).WillOnce(Return(Unit{}));
      },
      [&] {
        const auto listening_socket = ListeningSocket::Create(path);
        ASSERT_FALSE(listening_socket.hasError());
        const FileDescriptor stop(eventfd(0, EFD_CLOEXEC));
        ASSERT_GE(stop.GetValue(), 0);
        std::optional<bool> is_served;
        std::thread server_thread([&] {
          is_served =
              !server_->Serve(listening_socket.value().GetFd(), stop.GetValue())
                   .hasError();
        });

        const auto request = [&](Command command,
                                 const ArgumentWriter& arguments = {}) {
          return RequestThroughFile(path, MakeRequest(command, arguments));
        };
        EXPECT_EQ(
            request(Command::kInit,
                    ArgumentWriter().AddString("second_bank").AddBool(true)),
            kPassed);
        EXPECT_EQ(
            request(Command::kMakeVolume,
                    ArgumentWriter().AddString("rootfs").AddInt64(kVolumeSize)),
            kPassed);
        EXPECT_EQ(request(Command::kRemoveVolume,
                          ArgumentWriter().AddString("rootfs").AddBool(true)),
                  kPassed);
        EXPECT_EQ(
            request(Command::kUpdateVolume, ArgumentWriter()
                                                .AddString("rootfs")
                                                .AddString("/tmp/image.tar")
                                                .AddInt64(kSkipBytes)
                                                .AddInt64(kImageSize)),
            kPassed);
        EXPECT_EQ(request(Command::kMountVolume,
                          ArgumentWriter().AddString("rootfs").AddString(
                              "/mnt/bank")),
                  kPassed);
        EXPECT_EQ(request(Command::kUnmountVolume,
                          ArgumentWriter().AddString("/mnt/bank")),
                  kPassed);
        EXPECT_EQ(request(Command::kFormat), kPassed);
        EXPECT_EQ(request(Command::kAttach), kPassed);
        EXPECT_EQ(request(Command::kDetach), kPassed);
        EXPECT_EQ(request(Command::kDestroy), kPassed);
        EXPECT_EQ(request(Command::kFormat), kUnspecifiedFailure);

        EXPECT_EQ(eventfd_write(stop.GetValue(), 1), 0);
        server_thread.join();
        EXPECT_EQ(is_served, std::optional<bool>(true));
      });
}
