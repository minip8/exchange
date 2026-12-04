// Socket.hpp: ownership of the fd, and each operation on a single socket.
// Multi-socket behaviour (connect/accept) lives in ConnectionTest.cpp.

#include <gtest/gtest.h>
#include <sys/socket.h>

#include <cerrno>
#include <cstdint>
#include <utility>

#include "NetTestSupport.hpp"
#include "net/Endpoint.hpp"
#include "net/NetError.hpp"
#include "net/Socket.hpp"

namespace {
using namespace Exchange::Net;
using namespace Exchange::Net::Test;

// --- Ownership --------------------------------------------------------------

TEST(SocketTest, ConstructionTakesOwnershipOfALiveFd) {
  const Socket s{freshFd()};
  EXPECT_GE(s.fd(), 0);
  EXPECT_TRUE(isOpen(s.fd()));
}

TEST(SocketTest, DestructorCloses) {
  int n{-1};
  {
    const Socket s{freshFd()};
    n = s.fd();
  }
  EXPECT_FALSE(isOpen(n));
}

TEST(SocketTest, MoveConstructionTransfersOwnership) {
  Socket a{freshFd()};
  const int n{a.fd()};
  const Socket b{std::move(a)};
  EXPECT_EQ(a.fd(), -1) << "source is emptied";
  EXPECT_EQ(b.fd(), n) << "fd number is transferred";
  EXPECT_TRUE(isOpen(n)) << "fd stays open";
}

TEST(SocketTest, MovedFromDestructorDoesNotClose) {
  int n{-1};
  {
    Socket outer{freshFd()};
    n = outer.fd();
    {
      Socket inner{std::move(outer)};
      outer = std::move(inner);  // hand it back; `inner` dies empty
    }
    EXPECT_TRUE(isOpen(n)) << "moved-from destructor must not close";
  }
  EXPECT_FALSE(isOpen(n)) << "final owner's destructor closes";
}

TEST(SocketTest, MoveAssignmentClosesOldFdAndTakesNewOne) {
  Socket a{freshFd()};
  Socket b{freshFd()};
  const int old_a{a.fd()};
  const int old_b{b.fd()};
  a = std::move(b);
  EXPECT_FALSE(isOpen(old_a)) << "target's old fd is closed";
  EXPECT_EQ(a.fd(), old_b) << "target takes the source's fd";
  EXPECT_TRUE(isOpen(old_b)) << "taken fd stays open";
  EXPECT_EQ(b.fd(), -1) << "source is emptied";
}

// Through a reference so -Wself-move can't see it, which is also how
// self-moves arise in real code: two names, one object.
TEST(SocketTest, SelfMoveIsANoOp) {
  Socket a{freshFd()};
  const int n{a.fd()};
  Socket& alias{a};
  a = std::move(alias);
  EXPECT_EQ(a.fd(), n);
  EXPECT_TRUE(isOpen(n));
}

TEST(SocketTest, MoveAssignmentIntoEmptySocketClosesNothing) {
  Socket a{freshFd()};
  Socket b{std::move(a)};  // a is now empty
  const int n{b.fd()};
  a = std::move(b);
  EXPECT_EQ(a.fd(), n);
  EXPECT_TRUE(isOpen(n));
}

// --- open -------------------------------------------------------------------

TEST(SocketTest, OpenYieldsALiveCloseOnExecSocket) {
  auto s = openTcp();
  ASSERT_TRUE(succeeded(s));
  EXPECT_TRUE(s->valid());
  EXPECT_TRUE(isOpen(s->fd()));
  EXPECT_TRUE(isCloseOnExec(s->fd()));
}

// The kernel hands out the lowest free fd, so if the failed open leaked one,
// the next descriptor would come back with a different number.
TEST(SocketTest, FailedOpenReportsTheErrorAndLeaksNoFd) {
  int lowest{-1};
  {
    const Socket probe{freshFd()};
    lowest = probe.fd();
  }
  EXPECT_TRUE(
      failsWith(Socket::open(-67, SOCK_STREAM), NetOp::Socket, EAFNOSUPPORT));
  const Socket after{freshFd()};
  EXPECT_EQ(after.fd(), lowest);
}

// --- bind / listen ----------------------------------------------------------

TEST(SocketTest, ListenerBindsToLoopbackOnAKernelChosenPort) {
  auto listener = makeListener();
  ASSERT_TRUE(succeeded(listener));
  auto local = listener->localEndpoint();
  ASSERT_TRUE(succeeded(local));
  EXPECT_EQ(local->ip, Endpoint::kLoopback);
  EXPECT_NE(local->port.value, 0) << "kernel assigned a port";
  EXPECT_EQ(local->port.value, kernelPort(listener->fd()))
      << "localEndpoint agrees with the kernel";
}

// No SO_REUSEADDR on the second socket; on Linux that would not help anyway,
// against a listening socket.
TEST(SocketTest, BindingATakenPortFails) {
  auto listener = makeListener();
  ASSERT_TRUE(succeeded(listener));
  auto local = listener->localEndpoint();
  ASSERT_TRUE(succeeded(local));

  auto other = openTcp();
  ASSERT_TRUE(succeeded(other));
  EXPECT_TRUE(failsWith(other->bind(*local), NetOp::Bind, EADDRINUSE));
}

// Port 0 reads the same in either byte order, so a test that only ever binds
// port 0 cannot see a missing htons/ntohs. Bind a real number instead.
TEST(SocketTest, FixedPortRoundTripsInNetworkByteOrder) {
  const uint16_t port{freeLoopbackPort()};
  ASSERT_NE(port, 0) << "probe got a port";

  auto s = openTcp();
  ASSERT_TRUE(succeeded(s));
  const Endpoint want{Endpoint::loopback(Port{port})};
  ASSERT_TRUE(succeeded(s->bind(want)));
  EXPECT_EQ(kernelPort(s->fd()), port)
      << "bind hands the kernel the port in network byte order";
  auto got = s->localEndpoint();
  ASSERT_TRUE(succeeded(got));
  EXPECT_EQ(*got, want);
}

// listenTcp must bind what it is asked for: the listener tests above all use
// port 0, which a hardcoded port 0 would pass too.
TEST(SocketTest, ListenTcpListensOnTheRequestedEndpoint) {
  const uint16_t port{freeLoopbackPort()};
  ASSERT_NE(port, 0) << "probe got a port";

  const Endpoint want{Endpoint::loopback(Port{port})};
  auto listener = listenTcp(want);
  ASSERT_TRUE(succeeded(listener));
  auto got = listener->localEndpoint();
  ASSERT_TRUE(succeeded(got));
  EXPECT_EQ(*got, want);
  EXPECT_EQ(socketOption(listener->fd(), SO_ACCEPTCONN), 1) << "listening";
  EXPECT_EQ(socketOption(listener->fd(), SO_REUSEADDR), 1);
}

// listen() on a socket that was never bound still works: the kernel binds it
// first, to 0.0.0.0 and an ephemeral port.
TEST(SocketTest, ListenWithoutBindAutoBindsToAnyAddress) {
  auto s = openTcp();
  ASSERT_TRUE(succeeded(s));
  ASSERT_TRUE(succeeded(s->listen()));
  auto local = s->localEndpoint();
  ASSERT_TRUE(succeeded(local));
  EXPECT_EQ(local->ip, Endpoint::kAny);
  EXPECT_NE(local->port.value, 0);
}

// --- endpoint queries: error paths ------------------------------------------

TEST(SocketTest, LocalEndpointOnANonSocketFails) {
  const Socket notSocket{freshFd()};  // an open fd, but a dup of stdin
  EXPECT_TRUE(
      failsWith(notSocket.localEndpoint(), NetOp::GetSockName, ENOTSOCK));
}

// A moved-from Socket holds -1. Using it is deliberate here.
TEST(SocketTest, LocalEndpointOnAMovedFromSocketFails) {
  Socket s{freshFd()};
  const Socket taken{std::move(s)};
  EXPECT_TRUE(failsWith(s.localEndpoint(), NetOp::GetSockName, EBADF));
}

TEST(SocketTest, PeerEndpointOnAnUnconnectedSocketFails) {
  auto s = openTcp();
  ASSERT_TRUE(succeeded(s));
  EXPECT_TRUE(failsWith(s->peerEndpoint(), NetOp::GetPeerName, ENOTCONN));
}

}  // namespace
