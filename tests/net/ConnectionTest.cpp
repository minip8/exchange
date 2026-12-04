// Integration: several sockets cooperating over loopback.

#include <gtest/gtest.h>
#include <sys/socket.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "NetTestSupport.hpp"
#include "net/Endpoint.hpp"
#include "net/NetError.hpp"
#include "net/Socket.hpp"

namespace {
using namespace Exchange::Net;
using namespace Exchange::Net::Test;

// Every test here starts with a loopback listener on a kernel-chosen port.
// A fatal failure in SetUp skips the test body.
class ConnectionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto listener = makeListener();
    ASSERT_TRUE(succeeded(listener));
    auto server = listener->localEndpoint();
    ASSERT_TRUE(succeeded(server));
    m_listener.emplace(std::move(*listener));
    m_server = *server;
  }

  // optional only because Socket has no default constructor; always engaged
  // once SetUp succeeds.
  std::optional<Socket> m_listener;
  Endpoint m_server{};
};

TEST_F(ConnectionTest, ConnectAndAcceptGiveMirroredEndpoints) {
  auto client = openTcp();
  ASSERT_TRUE(succeeded(client));
  // Returns at once even though nobody has called accept(): the kernel
  // completes the handshake itself and parks the connection in the backlog.
  // That is why this test needs only one thread.
  ASSERT_TRUE(succeeded(client->connect(m_server)));

  auto accepted = m_listener->accept();
  ASSERT_TRUE(succeeded(accepted));
  auto& [conn, peer] = *accepted;

  EXPECT_TRUE(conn.valid());
  EXPECT_NE(conn.fd(), m_listener->fd()) << "accept returns a new socket";
  EXPECT_TRUE(isCloseOnExec(conn.fd()));

  auto clientLocal = client->localEndpoint();
  auto clientPeer = client->peerEndpoint();
  auto connLocal = conn.localEndpoint();
  auto connPeer = conn.peerEndpoint();
  ASSERT_TRUE(succeeded(clientLocal));
  ASSERT_TRUE(succeeded(clientPeer));
  ASSERT_TRUE(succeeded(connLocal));
  ASSERT_TRUE(succeeded(connPeer));

  EXPECT_EQ(*connLocal, m_server) << "server end sits on the listener";
  EXPECT_EQ(*clientPeer, m_server) << "client's peer is the listener";
  EXPECT_EQ(peer, *clientLocal) << "accept reports the client's endpoint";
  EXPECT_EQ(*connPeer, *clientLocal) << "server end's peer is the client";
  EXPECT_NE(clientLocal->port, m_server.port)
      << "client got its own ephemeral port";
}

TEST_F(ConnectionTest, ListenerKeepsAcceptingFurtherClients) {
  auto first = openTcp();
  ASSERT_TRUE(succeeded(first));
  ASSERT_TRUE(succeeded(first->connect(m_server)));
  ASSERT_TRUE(succeeded(m_listener->accept()));

  auto second = openTcp();
  ASSERT_TRUE(succeeded(second));
  ASSERT_TRUE(succeeded(second->connect(m_server)));
  auto accepted = m_listener->accept();
  ASSERT_TRUE(succeeded(accepted));

  auto secondLocal = second->localEndpoint();
  ASSERT_TRUE(succeeded(secondLocal));
  EXPECT_EQ(accepted->second, *secondLocal);
}

// Bound but not listening: the port stays reserved (nothing else can take it
// mid-test), but the kernel answers a connection attempt with a reset.
TEST_F(ConnectionTest, ConnectingToANonListeningPortIsRefused) {
  auto bound = openTcp();
  ASSERT_TRUE(succeeded(bound));
  ASSERT_TRUE(succeeded(bound->bind(Endpoint::loopback(Port{0}))));
  auto target = bound->localEndpoint();
  ASSERT_TRUE(succeeded(target));

  auto client = openTcp();
  ASSERT_TRUE(succeeded(client));
  EXPECT_TRUE(
      failsWith(client->connect(*target), NetOp::Connect, ECONNREFUSED));
}

std::span<const std::byte> bytes(std::string_view s) {
  return std::as_bytes(std::span{s});
}
std::string_view text(std::span<const std::byte> b) {
  return {reinterpret_cast<const char*>(b.data()), b.size()};
}

// A connected pair, client <-> server end, on top of ConnectionTest's
// listener.
class ConnectedTest : public ConnectionTest {
 protected:
  void SetUp() override {
    ConnectionTest::SetUp();
    if (HasFatalFailure()) return;
    auto client = openTcp();
    ASSERT_TRUE(succeeded(client));
    ASSERT_TRUE(succeeded(client->connect(m_server)));
    auto accepted = m_listener->accept();
    ASSERT_TRUE(succeeded(accepted));
    m_client.emplace(std::move(*client));
    m_conn.emplace(std::move(accepted->first));
  }

  std::optional<Socket> m_client;  // reset() to close the client end
  std::optional<Socket> m_conn;
};

// TCP is a byte stream: two sends can come out of one recv. (On loopback the
// bytes land in the receive queue during send(), so this is deterministic.)
TEST_F(ConnectedTest, BytesArriveInOrderWithNoMessageBoundaries) {
  ASSERT_TRUE(succeeded(sendAll(*m_client, bytes("hello"))));
  ASSERT_TRUE(succeeded(sendAll(*m_client, bytes("world"))));

  std::array<std::byte, 64> buf{};
  auto n = m_conn->recv(buf);
  ASSERT_TRUE(succeeded(n));
  EXPECT_EQ(text(std::span{buf}.first(*n)), "helloworld");
}

TEST_F(ConnectedTest, RecvReturnsZeroWhenPeerCloses) {
  m_client.reset();
  std::array<std::byte, 8> buf{};
  auto n = m_conn->recv(buf);
  ASSERT_TRUE(succeeded(n));
  EXPECT_EQ(*n, 0u);
}

// The first send after the peer closes succeeds (the kernel can't know yet);
// the peer answers it with a reset, so the second fails. Without MSG_NOSIGNAL
// that second send would kill the test process with SIGPIPE.
TEST_F(ConnectedTest, SendToClosedPeerFailsWithEpipeNotSigpipe) {
  m_client.reset();
  EXPECT_TRUE(succeeded(m_conn->send(bytes("x"))));
  EXPECT_TRUE(failsWith(m_conn->send(bytes("x")), NetOp::Send, EPIPE));
}

TEST_F(ConnectedTest, RecvExactReturnsShortCountThenZeroOnClose) {
  ASSERT_TRUE(succeeded(sendAll(*m_client, bytes("abc"))));
  m_client.reset();

  std::array<std::byte, 10> buf{};
  auto first = recvExact(*m_conn, buf);
  ASSERT_TRUE(succeeded(first));
  EXPECT_EQ(*first, 3u) << "peer closed mid-message";
  auto second = recvExact(*m_conn, buf);
  ASSERT_TRUE(succeeded(second));
  EXPECT_EQ(*second, 0u) << "peer closed between messages";
}

// 8 MiB is far more than the socket buffers hold, so the reader must run
// concurrently: with nobody reading, a blocking sender stalls once they fill.
// recv() returns whatever has arrived, so recvExact's resume path runs many
// times. (A blocking send() on Linux usually queues everything before
// returning; sendAll's resume path really runs with signals or non-blocking
// sockets.)
TEST_F(ConnectedTest, SendAllAndRecvExactMoveALargePayloadIntact) {
  std::vector<std::byte> out(8 << 20);
  std::vector<std::byte> in(out.size());
  for (std::size_t i = 0; i < out.size(); ++i) {
    out[i] = static_cast<std::byte>(i * 31 + 7);
  }

  std::expected<std::size_t, NetError> received;
  {
    std::jthread reader([&] { received = recvExact(*m_conn, in); });
    EXPECT_TRUE(succeeded(sendAll(*m_client, out)));
    m_client.reset();  // if sendAll failed, EOF unblocks the reader
  }  // joins

  ASSERT_TRUE(succeeded(received));
  EXPECT_EQ(*received, out.size());
  EXPECT_TRUE(out == in);
}

}  // namespace
