#pragma once

// Shared helpers for the net tests: kernel-side probes that check Socket
// independently of its own reporting, plus GoogleTest glue for NetError.

#include <arpa/inet.h>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <expected>
#include <format>
#include <ostream>
#include <utility>

#include "net/Endpoint.hpp"
#include "net/NetError.hpp"
#include "net/Protocol.hpp"
#include "net/Socket.hpp"
#include "types/OrderSide.hpp"
#include "utility/EnumToString.hpp"

// GoogleTest finds PrintTo by ADL, so these must live in the types' own
// namespace. They make a failed EXPECT_EQ print "127.0.0.1:8080" rather than a
// raw byte dump.
namespace Exchange::Net {
inline void PrintTo(const NetError& e, std::ostream* os) {
  *os << std::format("{}", e);
}
inline void PrintTo(Ipv4 ip, std::ostream* os) {
  *os << std::format("{}.{}.{}.{}", ip.value >> 24, (ip.value >> 16) & 0xFF,
                     (ip.value >> 8) & 0xFF, ip.value & 0xFF);
}
inline void PrintTo(Port port, std::ostream* os) { *os << port.value; }
inline void PrintTo(const Endpoint& e, std::ostream* os) {
  PrintTo(e.ip, os);
  *os << ':' << e.port.value;
}
}  // namespace Exchange::Net

namespace Exchange::Net::Wire {
inline void PrintTo(DecodeError e, std::ostream* os) {
  *os << std::format("{}", e);
}
inline void PrintTo(RejectReason r, std::ostream* os) {
  *os << enum_to_string(r);
}
}  // namespace Exchange::Net::Wire

namespace Exchange::Types {
inline void PrintTo(OrderSide s, std::ostream* os) { *os << enum_to_string(s); }
}  // namespace Exchange::Types

namespace Exchange::Net::Test {

// Asks the kernel rather than the object: F_GETFD fails with EBADF iff `fd`
// is not an open descriptor in this process. Fd numbers are reused (the
// lowest free one is handed out next), so call this immediately after the
// event under test, before anything else can open a file.
inline bool isOpen(int fd) { return ::fcntl(fd, F_GETFD) != -1; }

inline bool isCloseOnExec(int fd) {
  return (::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0;
}

// A fresh descriptor to own. dup(0) is cheap and needs no networking.
inline int freshFd() { return ::dup(0); }

// The bound port straight from the kernel, decoded here rather than through
// Socket/Endpoint, so it is an independent check on their byte-order
// handling. A round trip through Socket alone cannot catch a conversion
// missing on *both* sides (bind and localEndpoint): the two mistakes cancel.
inline uint16_t kernelPort(int fd) {
  sockaddr_in si{};
  socklen_t len{sizeof(si)};
  if (::getsockname(fd, reinterpret_cast<sockaddr*>(&si), &len) == -1) return 0;
  return ntohs(si.sin_port);
}

inline std::expected<Socket, NetError> openTcp() {
  return Socket::open(AF_INET, SOCK_STREAM);
}

// A loopback listener on a kernel-chosen port (port 0), so tests never clash
// with each other, or with anything else on the machine.
inline std::expected<Socket, NetError> makeListener() {
  return listenTcp(Endpoint::loopback(Port{0}));
}

// A SOL_SOCKET option read straight from the kernel, e.g. SO_ACCEPTCONN
// (is it listening?) or SO_REUSEADDR. -1 if the query itself fails.
inline int socketOption(int fd, int name) {
  int value{0};
  socklen_t len{sizeof(value)};
  if (::getsockopt(fd, SOL_SOCKET, name, &value, &len) == -1) return -1;
  return value;
}

// A loopback port number the kernel knows is free: bind port 0, read back
// what it picked, release it. Something else could grab it before the
// caller rebinds, but these are tests, not a fortress. 0 on failure.
inline uint16_t freeLoopbackPort() {
  auto probe = openTcp();
  if (!probe || !probe->bind(Endpoint::loopback(Port{0}))) return 0;
  return kernelPort(probe->fd());
}

// ASSERT_TRUE(succeeded(r)): on failure, prints the NetError.
template <typename T>
::testing::AssertionResult succeeded(const std::expected<T, NetError>& r) {
  if (r) return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure()
         << "failed with " << std::format("{}", r.error());
}

// EXPECT_TRUE(failsWith(r, op, err)): `r` failed, with exactly this op and
// errno.
template <typename T>
::testing::AssertionResult failsWith(const std::expected<T, NetError>& r,
                                     NetOp op, int err) {
  const NetError want{.op = op, .err = err};
  if (r) {
    return ::testing::AssertionFailure()
           << "succeeded; expected " << std::format("{}", want);
  }
  if (r.error().op != op || r.error().err != err) {
    return ::testing::AssertionFailure()
           << "got " << std::format("{}", r.error()) << "; expected "
           << std::format("{}", want);
  }
  return ::testing::AssertionSuccess();
}

}  // namespace Exchange::Net::Test
