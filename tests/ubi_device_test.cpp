// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2023 Siklu Communication Ltd.
 * Copyright (C) 2023-2026 Ceragon Networks Ltd.
 */

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

#include "FlashTestConfig.h"
#include "MtdTable.h"
#include "UbiDevice.h"

using testing::_;
using testing::InSequence;
using testing::Return;
using ubi_device_server::IMtdTable;
using ubi_device_server::MakeUnexpected;
using ubi_device_server::MtdTable;
using ubi_device_server::UbiDevice;
using ubi_device_server::Unit;

namespace {
// constants for UBI create volume
constexpr uint32_t kKiloByte = 1024;
constexpr uint32_t kMegaByte = kKiloByte * kKiloByte;
constexpr uint32_t kUbiVolumeSize = (180 * kMegaByte);
constexpr std::string_view kUbiVolumeName = "rootfs";

// constants for UBI update volume
const std::string kUbiVolumeUpdateTestFile =
    testing::TempDir() + "ubi_update_test_file";
constexpr uint32_t kVolumeUpdateTestBufferSize = (64 * kKiloByte);
constexpr uint32_t kVolumeUpdateTestBytesToSkip = 12345;
constexpr uint32_t kVolumeUpdateTestSize = (30 * kKiloByte) + 16;
// The file system that MountUnmountVolume writes to the volume, with one file
const std::string kTestRootfsDir = testing::TempDir() + "ubi_test_rootfs";
const std::string kTestFileRelativeName = "/etc/test-file";
const std::string kTestFileContent = "ubi-device-server flash test\n";
const std::string kTestUbifsFileName = testing::TempDir() + "test_image.ubifs";
const std::string kMountDir = testing::TempDir() + "ubi_test_mount";

// Run a program and wait for it, 0 if it exited with 0
int32_t RunProgram(const std::vector<std::string>& arguments) {
  std::vector<char*> argv;
  argv.reserve(arguments.size() + 1);
  for (const auto& argument : arguments) {
    argv.push_back(const_cast<char*>(argument.c_str()));
  }
  argv.push_back(nullptr);
  const pid_t pid = fork();
  if (pid == 0) {
    execv(argv[0], argv.data());
    _exit(127);
  }
  if (pid < 0) {
    return -1;
  }
  int32_t status = 0;
  if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) {
    return -1;
  }
  return WEXITSTATUS(status);
}

/*-------------------
  FIXTURE Test class
-------------------*/
/**
 * A fixture class to test UbiDevice functionality
 */
class UbiDeviceTest : public testing::Test {
 public:
  // This is called only once to verify there is no mount of the non-running
  // bank before the tests - no need to restore it since the image in the non
  // running bank is destroyed anyway
  static void SetUpTestSuite() { umount(kMountDir.c_str()); }

  /**
   * @brief gtest SetUp method
   *
   */
  virtual void SetUp();

  /**
   * @brief gtest TearDown method
   *
   */
  virtual void TearDown();

  std::shared_ptr<UbiDevice> ubi_device_;
  std::string standby_bank_str_;

  /**
   * @brief - init the standby bank attribute
   *
   */
  void InitStandbyBankStr(void);

  /**
   * @brief create UbiDevice object and init the attribute
   *
   */
  void InitUbiDeviceObject(bool);
};

// InitStandbyBankStr
void UbiDeviceTest::InitStandbyBankStr(void) {
  const auto mtd_name = flash_test::GetTestMtdName();
  if (!mtd_name.has_value()) {
    GTEST_SKIP() << flash_test::kSkipMessage;
  }
  standby_bank_str_ = *mtd_name;
}

// InitUbiDeviceObject
void UbiDeviceTest::InitUbiDeviceObject(bool is_to_format_first = false) {
  auto get_mtd_num_result = MtdTable().GetMtdNum(standby_bank_str_);

  ASSERT_FALSE(get_mtd_num_result.hasError())
      << "GetMtdNum failed! error code = " << int(get_mtd_num_result.error())
      << " mtd_device_name " << standby_bank_str_;

  auto ubi_device_impl =
      std::make_shared<UbiDevice>(get_mtd_num_result.value());

  const auto attach_result = ubi_device_impl->Init(is_to_format_first);
  ASSERT_FALSE(attach_result.hasError())
      << "ubi_device_.Attach failed! "
      << " error=" << int(attach_result.error());

  ubi_device_ = ubi_device_impl;
}

// SetUp
void UbiDeviceTest::SetUp() { InitStandbyBankStr(); }

void UbiDeviceTest::TearDown() {
  ubi_device_.reset();

  // remove possibly created files
  std::filesystem::remove(kMountDir);
  std::filesystem::remove(kTestUbifsFileName);
  std::filesystem::remove(kUbiVolumeUpdateTestFile);
  std::filesystem::remove_all(kTestRootfsDir);
}

class UbiDeviceVolumeTest : public UbiDeviceTest {
  /**
   * @brief gtest SetUp method
   *
   */
  virtual void SetUp();

  /**
   * @brief gtest TearDown method
   *
   */
  virtual void TearDown();
};

void UbiDeviceVolumeTest::SetUp() {
  InitStandbyBankStr();
  if (IsSkipped()) {
    return;
  }
  InitUbiDeviceObject(true);

  // make sure there is not already created UBI volume by removing it (here it
  // is OK to fail - so no asserts are added)
  bool is_to_print_log_error = false;
  ubi_device_->RemoveVolume(std::string(kUbiVolumeName), is_to_print_log_error);

  // make volume
  auto make_volume_result =
      ubi_device_->MakeVolume(std::string(kUbiVolumeName), kUbiVolumeSize);
  ASSERT_TRUE(!make_volume_result.hasError())
      << "ubi_device_.MakeVolume failed! "
      << " error=" << int(make_volume_result.error()) << " errno=" << errno;
}
void UbiDeviceVolumeTest::TearDown() {
  // remove volume
  if (ubi_device_) {
    auto remove_volume_result =
        ubi_device_->RemoveVolume(std::string(kUbiVolumeName));
    EXPECT_TRUE(!remove_volume_result.hasError())
        << "ubi_device_.RemoveVolume failed! "
        << " error=" << int(remove_volume_result.error()) << " errno=" << errno;
  }
  UbiDeviceTest::TearDown();
}

struct MockUbiDeviceForUbiDeviceTests : public UbiDevice {
  explicit MockUbiDeviceForUbiDeviceTests(IMtdTable::MtdNum mtd_num)
      : UbiDevice{mtd_num} {
    ON_CALL(*this, Attach).WillByDefault(Return(Unit{}));
    ON_CALL(*this, Detach).WillByDefault(Return(Unit{}));
    ON_CALL(*this, Format).WillByDefault(Return(Unit{}));

    EXPECT_CALL(*this, Attach()).Times(0);
    EXPECT_CALL(*this, Detach()).Times(0);
    EXPECT_CALL(*this, Format()).Times(0);
  }

  MOCK_METHOD(Result, Attach, (), (override));
  MOCK_METHOD(Result, Detach, (), (override));
  MOCK_METHOD(Result, Format, (), (override));
};

// The MTD number of the mocked UbiDevice: no MTD device is opened
constexpr IMtdTable::MtdNum kMockMtdNum = 7;
}  // namespace
/*-------
  TESTS
--------*/

// The rule of UbiDevice::Init on when to format, with Attach, Detach and Format
// mocked: these tests touch no flash and always run
TEST(UbiDeviceInitTest, Init_Success_no_format_firs) {
  MockUbiDeviceForUbiDeviceTests ubi_device_mock(kMockMtdNum);

  InSequence sequence;
  EXPECT_CALL(ubi_device_mock, Detach()).Times(1);
  EXPECT_CALL(ubi_device_mock, Attach()).Times(1);

  constexpr auto is_to_format_first = false;
  const auto attach_result = ubi_device_mock.Init(is_to_format_first);
  ASSERT_FALSE(attach_result.hasError());
}

TEST(UbiDeviceInitTest, Init_Success_with_format_first) {
  MockUbiDeviceForUbiDeviceTests ubi_device_mock(kMockMtdNum);

  InSequence sequence;
  EXPECT_CALL(ubi_device_mock, Detach()).Times(1);
  EXPECT_CALL(ubi_device_mock, Format()).Times(1);
  EXPECT_CALL(ubi_device_mock, Attach()).Times(1);

  constexpr auto is_to_format_first = true;
  const auto attach_result = ubi_device_mock.Init(is_to_format_first);
  ASSERT_FALSE(attach_result.hasError());
}

TEST(UbiDeviceInitTest, Init_Success_after_formatting_nonformatted_partition) {
  MockUbiDeviceForUbiDeviceTests ubi_device_mock(kMockMtdNum);

  InSequence sequence;
  const auto nonforrmatted_partition_err_code =
      static_cast<int32_t>(UbiDevice::ErrorCode::kAttachCannotAttachMtdDevice);
  EXPECT_CALL(ubi_device_mock, Detach()).Times(1);
  EXPECT_CALL(ubi_device_mock, Attach())
      .Times(1)
      .WillOnce(Return(MakeUnexpected(nonforrmatted_partition_err_code)));
  EXPECT_CALL(ubi_device_mock, Format()).Times(1);
  EXPECT_CALL(ubi_device_mock, Attach()).Times(1).WillOnce(Return(Unit{}));

  constexpr auto is_to_format_first = false;
  const auto attach_result = ubi_device_mock.Init(is_to_format_first);
  ASSERT_FALSE(attach_result.hasError());
}

TEST(UbiDeviceInitTest, Init_Failed_after_Attach_error) {
  MockUbiDeviceForUbiDeviceTests ubi_device_mock(kMockMtdNum);

  InSequence sequence;
  const auto err_code =
      static_cast<int32_t>(UbiDevice::ErrorCode::kAttachCannotAttachMtdDevice) +
      1;
  EXPECT_CALL(ubi_device_mock, Detach()).Times(1);
  EXPECT_CALL(ubi_device_mock, Attach())
      .Times(1)
      .WillOnce(Return(MakeUnexpected(err_code)));

  constexpr auto is_to_format_first = false;
  const auto attach_result = ubi_device_mock.Init(is_to_format_first);
  ASSERT_TRUE(attach_result.hasError());
}

// test the UbiDevice Attach / Detach functionality by command
TEST_F(UbiDeviceTest, AttachDetachByCommand) {
  InitUbiDeviceObject();

  // the object  start its life as attached
  {
    auto attach_result = ubi_device_->Attach();
    ASSERT_TRUE(attach_result.hasError())
        << "ubi_device_.Attach succeeded but it should have failed since the "
           "object is already attached!"
        << " error=" << int(attach_result.error()) << " errno=" << errno;
  }
  {
    auto detach_result = ubi_device_->Detach();
    ASSERT_TRUE(!detach_result.hasError())
        << "ubi_device_.Detach failed!"
        << " error=" << int(detach_result.error()) << " errno=" << errno;
  }
  {
    auto detach_result = ubi_device_->Detach();
    ASSERT_TRUE(detach_result.hasError())
        << "ubi_device_.Detach succeeded but it should have failed since the "
           "object is already detached!"
        << " error=" << int(detach_result.error()) << " errno=" << errno;
  }
}

// test the format by command
TEST_F(UbiDeviceTest, Format) {
  InitUbiDeviceObject();

  {
    auto format_result = ubi_device_->Format();
    ASSERT_TRUE(format_result.hasError())
        << "ubi_device_.Format succeeded but it should have failed since the "
           "device is not detached!";
  }
  {
    auto detach_result = ubi_device_->Detach();
    ASSERT_TRUE(!detach_result.hasError())
        << "ubi_device_.Detach failed!"
        << " error=" << int(detach_result.error()) << " errno=" << errno;
  }

  {
    auto format_result = ubi_device_->Format();
    ASSERT_TRUE(!format_result.hasError())
        << "ubi_device_.Format failed!"
        << " error=" << int(format_result.error()) << " errno=" << errno;
  }
}

// test the mount function if the bank is empty
TEST_F(UbiDeviceTest, MountNoVolume) {
  InitUbiDeviceObject();

  // make sure there is not already created UBI volume by removing it (here it
  // is OK to fail - so no asserts are added)
  bool is_to_print_log_error = false;
  ubi_device_->RemoveVolume(std::string(kUbiVolumeName), is_to_print_log_error);

  // mount the volume
  auto mount_volume_result =
      ubi_device_->MountVolume(std::string(kUbiVolumeName), kMountDir);
  ASSERT_TRUE(mount_volume_result.hasError())
      << "ubi_device.MountVolume succeeded without a volume!"
      << " volume name=" << kUbiVolumeName << " tmp target dir=" << kMountDir
      << " error=" << int(mount_volume_result.error()) << " errno=" << errno;

  ASSERT_TRUE(
      mount_volume_result.error() ==
      static_cast<int32_t>(UbiDevice::ErrorCode::kCannotFindUbiVolumeError))
      << "mount failed with no volume but error code="
      << int(mount_volume_result.error()) << " instead of "
      << static_cast<int32_t>(UbiDevice::ErrorCode::kCannotFindUbiVolumeError);
}

// test the UbiDevice MakeVolume/RemoveVolume functionality
TEST_F(UbiDeviceVolumeTest, MakeRemoveVolume) {
  // Test is empty since the MakeVolume/ RemoveVolume are inside
  // UbiDeviceVolumeTest
  // constructor (MakeVolume) and destructor (RemoveVolume)
}

// test the UbiDevice UpdateVolume functionality
TEST_F(UbiDeviceVolumeTest, UpdateVolume) {
  // create bytes vector and init it with sequential numbers 0,1,2,3,...
  std::vector<uint8_t> write_vec(kVolumeUpdateTestBufferSize);
  std::iota(std::begin(write_vec), std::end(write_vec), 0);

  // write the write vector to temp file
  std::ofstream out_file(kUbiVolumeUpdateTestFile, std::ios::binary);
  ASSERT_TRUE(out_file) << "creation of file " << kUbiVolumeUpdateTestFile
                        << " failed!";
  out_file.write(reinterpret_cast<const char*>(write_vec.data()),
                 write_vec.size());
  out_file.close();

  // update the volume with the temp file
  auto update_volume_result = ubi_device_->UpdateVolume(
      std::string(kUbiVolumeName), kUbiVolumeUpdateTestFile,
      kVolumeUpdateTestBytesToSkip, kVolumeUpdateTestSize);
  ASSERT_TRUE(!update_volume_result.hasError())
      << "ubi_device_.UpdateVolume failed! "
      << "bytes_to_skip=" << kVolumeUpdateTestBytesToSkip
      << " error=" << int(update_volume_result.error()) << " errno=" << errno;

  // get the UBI volume file by volume name
  auto get_ubi_volume_file_result =
      ubi_device_->GetUbiVolumeFile(std::string(kUbiVolumeName));
  ASSERT_TRUE(!get_ubi_volume_file_result.hasError())
      << "ubi_device_.GetUbiVolumeFile failed! "
      << " error=" << int(get_ubi_volume_file_result.error())
      << " errno=" << errno;
  std::string ubi_device_volume_file =
      std::move(get_ubi_volume_file_result.value());

  // read the UBI volume file to a read bytes vector
  std::ifstream in_file(ubi_device_volume_file, std::ios::binary);
  ASSERT_TRUE(in_file) << "open ubi volume file " << ubi_device_volume_file
                       << " for read failed!";
  std::vector<uint8_t> read_vec(write_vec.size());
  in_file.read((char*)&read_vec[0], write_vec.size());
  in_file.close();

  int memcmp_result =
      memcmp(read_vec.data(), write_vec.data() + kVolumeUpdateTestBytesToSkip,
             kVolumeUpdateTestSize);

  ASSERT_TRUE(memcmp_result == 0)
      << "UBI update volume read-write check failed! ubi volume file="
      << ubi_device_volume_file << "read_vec starts with: " << int(read_vec[0])
      << "-" << int(read_vec[1]) << "-" << int(read_vec[2])
      << "write_vec starts with: "
      << int(write_vec[kVolumeUpdateTestBytesToSkip + 0]) << "-"
      << int(write_vec[kVolumeUpdateTestBytesToSkip + 1]) << "-"
      << int(write_vec[kVolumeUpdateTestBytesToSkip + 2]);

  // assure that no extra bytes were written (that it stops in size)
  memcmp_result =
      memcmp(read_vec.data(), write_vec.data() + kVolumeUpdateTestBytesToSkip,
             kVolumeUpdateTestBufferSize -
                 kVolumeUpdateTestBytesToSkip);  // ignoring the size

  ASSERT_FALSE(memcmp_result == 0)
      << "UBI update volume read-write check succeeded with value more than "
         "expected size! ubi volume file="
      << ubi_device_volume_file << "expected size=" << kVolumeUpdateTestSize
      << "actual written bytes="
      << kVolumeUpdateTestBufferSize - kVolumeUpdateTestBytesToSkip;
}

// test the UbiDevice MountVolume-UnmountVolume functionalities
TEST_F(UbiDeviceVolumeTest, MountUnmountVolume) {
  // make ubifs test image

  std::filesystem::create_directories(kTestRootfsDir + "/etc");
  std::ofstream(kTestRootfsDir + kTestFileRelativeName) << kTestFileContent;
  EXPECT_EQ(
      0, RunProgram(
             {"/usr/sbin/mkfs.ubifs", "-r", kTestRootfsDir, "-o",
              kTestUbifsFileName, "-m",
              std::to_string(UbiDevice::kUbifsMinimumIOUnitSize), "-e",
              std::to_string(UbiDevice::kUbifsLogicalEraseBlockSize), "-c",
              std::to_string(UbiDevice::kUbifsMaximumLogicalEraseBlockCount)}))
      << "/usr/sbin/mkfs.ubifs failed, rootfs=" << kTestRootfsDir
      << " image=" << kTestUbifsFileName;

  // update the volume with the temp file
  auto update_volume_result = ubi_device_->UpdateVolume(
      std::string(kUbiVolumeName), kTestUbifsFileName);
  ASSERT_TRUE(!update_volume_result.hasError())
      << "ubi_device_.UpdateVolume failed! "
      << "kUbiVolumeName=" << kUbiVolumeName
      << " image file=" << kTestUbifsFileName << " errno=" << errno;

  // mount the volume
  auto mount_volume_result =
      ubi_device_->MountVolume(std::string(kUbiVolumeName), kMountDir);
  ASSERT_TRUE(!mount_volume_result.hasError())
      << "ubi_device.MountVolume failed!"
      << " volume name=" << kUbiVolumeName << " tmp target dir=" << kMountDir
      << " error=" << int(mount_volume_result.error()) << " errno=" << errno;

  // the file in the mounted volume is the one that was written
  const std::string mounted_file_name = kMountDir + kTestFileRelativeName;
  std::ifstream mounted_file(mounted_file_name, std::ios::binary);
  ASSERT_TRUE(mounted_file)
      << "failed to open " << mounted_file_name << " after mount";
  const std::string mounted_content{
      std::istreambuf_iterator<char>(mounted_file),
      std::istreambuf_iterator<char>()};
  mounted_file.close();
  EXPECT_EQ(mounted_content, kTestFileContent);

  // unmount volume
  auto unmount_volume_result = ubi_device_->UnmountVolume(kMountDir);
  ASSERT_TRUE(!unmount_volume_result.hasError())
      << "ubi_device.MountVolume failed! "
      << " dir to unmount=" << kMountDir
      << " error=" << int(unmount_volume_result.error());
}
