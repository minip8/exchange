// Integration: several sockets cooperating over loopback.

#include <gtest/gtest.h>
#include <sys/socket.h>

#include <cerrno>
#include <optional>
#include <utility>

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

}  // namespace
