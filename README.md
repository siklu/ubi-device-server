# ubi-device-server

A small server that does UBI operations on an MTD partition for its clients:
attach and detach, format, make, remove, update, mount and unmount a volume.
Clients send requests over a Unix stream socket, `/run/ubi-device-server.sock`.
Ceragon Networks uses it to write software images to the flash of its radios.

The server links the libraries of [mtd-utils](http://www.linux-mtd.infradead.org/)
and holds code taken from its ubi-utils: `ubiformat.c`, `ubiattach.c`,
`ubidetach.c`, `ubimkvol.c`, `ubirmvol.c` and `ubiupdatevol.c` (the header of
`server/UbiDevice.cpp` names their authors and licenses). Its clients do not
link either: they talk to the server through the protocol library.

## Contents

| Path | What | License |
|---|---|---|
| `server/` | The server: `ubi-device-server` | GPL-2.0-only (`LICENSE`) |
| `protocol/` | The protocol between the server and a client: framing, arguments, socket I/O. Static library `ubi-device-protocol` | MIT (`protocol/LICENSE`) |
| `tests/` | Unit tests of both (gtest, gmock) | GPL-2.0-only |
| `ubi-device-server.service` | The systemd unit (`Type=notify`) | GPL-2.0-only |

The protocol is described in `protocol/UbiDeviceProtocol.h`. The socket file
is created with mode 0600: only root can connect.

## Build

Needs a C++17 compiler, CMake 3.16 or later, glog, libsystemd, and the static
libraries and headers of mtd-utils: `libubi.a`, `libmtd.a`, `libscan.a`,
`libubigen.a`, and `libubi.h`, `libmtd.h`, `libscan.h`, `libubigen.h`,
`common.h`, `xalloc.h`, `mtd/ubi-media.h`, and `config.h`, which `common.h`
includes. The `make install` of mtd-utils installs none of them: take the
libraries and `include/config.h` from its build directory, and the other
headers from its source directory, `include/`.

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/usr \
    -DSYSTEMD_SYSTEM_UNIT_DIR=/lib/systemd/system
cmake --build build
cmake --install build
```

The unit starts `/usr/bin/ubi-device-server`, so the install prefix is `/usr`.

The install gives the server, its unit, and the protocol library with its
headers and a CMake package (`find_package(ubi-device-protocol)`, target
`ubi-device-protocol::ubi-device-protocol`) for clients.

## Tests

```sh
cmake -B build -DUBI_DEVICE_SERVER_BUILD_TESTS=ON
cmake --build build
build/ubi-device-server-tests
```

The flash tests attach, format and write a real MTD partition, as root. They
run only when `UBI_FLASH_TEST_MTD` names a partition that they may erase, and
are skipped otherwise.
