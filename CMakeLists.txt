# SPDX-License-Identifier: GPL-2.0-only
#
# Copyright (C) 2020-2023 Siklu Communication Ltd.
# Copyright (C) 2023-2026 Ceragon Networks Ltd.
#
# ubi-device-server: a GPL-2.0-only program that does UBI operations on an MTD
# partition for its clients, over a Unix socket. It links the libraries of
# mtd-utils and holds code taken from them, so that its clients do not.
#
# ubi-device-protocol: the protocol between the server and a client, MIT, so
# that a client of any license can link it. It needs nothing but the C and C++
# runtime.
cmake_minimum_required(VERSION 3.16)
project(ubi-device-server VERSION 1.0.0 LANGUAGES CXX)

include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra -Wnon-virtual-dtor -Wno-unused-parameter)

option(UBI_DEVICE_SERVER_WERROR "Treat compiler warnings as errors" ON)
option(UBI_DEVICE_SERVER_BUILD_TESTS "Build the unit tests (gtest, gmock)" OFF)
set(SYSTEMD_SYSTEM_UNIT_DIR "${CMAKE_INSTALL_PREFIX}/lib/systemd/system"
    CACHE PATH "Where the systemd unit of the server is installed")

if(UBI_DEVICE_SERVER_WERROR)
  add_compile_options(-Werror)
endif()

# ubi-device-protocol (MIT)

add_library(ubi-device-protocol STATIC
    protocol/ArgumentReader.cpp
    protocol/ArgumentWriter.cpp
    protocol/SocketIo.cpp
    protocol/UbiDeviceProtocol.cpp
)
target_include_directories(ubi-device-protocol PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/protocol>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/ubi-device-protocol>
)
# The headers need C++17, in a client too
target_compile_features(ubi-device-protocol PUBLIC cxx_std_17)
set(UBI_DEVICE_PROTOCOL_HEADERS
    protocol/ArgumentReader.h
    protocol/ArgumentWriter.h
    protocol/SocketIo.h
    protocol/UbiDeviceProtocol.h
)

install(TARGETS ubi-device-protocol EXPORT ubi-device-protocol-targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES ${UBI_DEVICE_PROTOCOL_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/ubi-device-protocol)
install(EXPORT ubi-device-protocol-targets
    NAMESPACE ubi-device-protocol::
    FILE ubi-device-protocol-config.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ubi-device-protocol)
# A client may ask for a version: find_package(ubi-device-protocol 1.0)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/ubi-device-protocol-config-version.cmake
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/ubi-device-protocol-config-version.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ubi-device-protocol)

# ubi-device-server (GPL-2.0-only)

# The static libraries of mtd-utils and their headers (libubi.h, libmtd.h,
# libscan.h, libubigen.h, common.h)
find_library(UBI_LIBRARY ubi REQUIRED)
find_library(MTD_LIBRARY mtd REQUIRED)
find_library(SCAN_LIBRARY scan REQUIRED)
find_library(UBIGEN_LIBRARY ubigen REQUIRED)
find_path(MTD_UTILS_INCLUDE_DIR libubi.h REQUIRED)
find_library(GLOG_LIBRARY glog REQUIRED)
find_path(GLOG_INCLUDE_DIR glog/logging.h REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)

add_library(ubi-device-server-code STATIC
    server/IMtdTable.cpp
    server/IUbiDeviceOps.cpp
    server/IUbiDeviceOpsFactory.cpp
    server/MtdTable.cpp
    server/UbiDevice.cpp
    server/UbiDeviceFactory.cpp
    server/UbiDeviceServer.cpp
    server/UnixSocket.cpp
)
target_include_directories(ubi-device-server-code PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/server
    ${MTD_UTILS_INCLUDE_DIR}
    ${GLOG_INCLUDE_DIR}
)
target_link_libraries(ubi-device-server-code PUBLIC
    ubi-device-protocol
    ${GLOG_LIBRARY}
    ${SCAN_LIBRARY}
    ${UBI_LIBRARY}
    ${MTD_LIBRARY}
    ${UBIGEN_LIBRARY}
)

add_executable(ubi-device-server server/UbiDeviceServerMain.cpp)
# libsystemd is LGPL-2.1-or-later, which a GPL-2.0-only program may link
target_link_libraries(ubi-device-server PRIVATE
    ubi-device-server-code PkgConfig::SYSTEMD)

install(TARGETS ubi-device-server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ubi-device-server.service DESTINATION ${SYSTEMD_SYSTEM_UNIT_DIR})

# Unit tests. The flash tests in them run only when UBI_FLASH_TEST_MTD names
# an MTD partition that they may erase (tests/FlashTestConfig.h).

if(UBI_DEVICE_SERVER_BUILD_TESTS)
  find_library(GTEST_LIBRARY gtest REQUIRED)
  find_library(GMOCK_LIBRARY gmock REQUIRED)
  find_library(GMOCK_MAIN_LIBRARY gmock_main REQUIRED)
  find_package(Threads REQUIRED)

  add_executable(ubi-device-server-tests
      tests/mtd_table_test.cpp
      tests/ubi_device_arguments_test.cpp
      tests/ubi_device_factory_test.cpp
      tests/ubi_device_protocol_test.cpp
      tests/ubi_device_server_test.cpp
      tests/ubi_device_test.cpp
      tests/unix_socket_test.cpp
  )
  target_include_directories(ubi-device-server-tests PRIVATE tests)
  target_link_libraries(ubi-device-server-tests PRIVATE
      ubi-device-server-code
      ${GMOCK_MAIN_LIBRARY}
      ${GMOCK_LIBRARY}
      ${GTEST_LIBRARY}
      Threads::Threads
  )
  install(TARGETS ubi-device-server-tests
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
