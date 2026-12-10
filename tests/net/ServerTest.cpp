// Server.hpp: serveConnection end to end over a socketpair. The server runs on
// a thread; the test is the client, speaking the wire protocol through
// encode / decodeServerMessage.

#include <gtest/gtest.h>
#include <sys/socket.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "NetTestSupport.hpp"
#include "engine/MatchingEngine.hpp"
#include "engine/OrderBook.hpp"
#include "net/Protocol.hpp"
#include "net/Server.hpp"
#include "net/Session.hpp"
#include "net/Socket.hpp"
#include "types/Symbol.hpp"

namespace {
using namespace Exchange::Net;
using Exchange::Engine::MatchingEngine;
using Exchange::Engine::OrderBook;
using Exchange::Types::Symbol;
using Wire::RejectReason;

constexpr std::size_t kVersionOffset = 3;

Wire::NewOrder newOrder(std::uint64_t clientOrderId,
                        std::uint8_t side = Wire::kSideBuy) {
  Wire::NewOrder o{
      .clientOrderId = clientOrderId,
      .price = 100,
      .quantity = 10,
      .side = side,
  };
  std::ranges::copy(std::string_view{"AAPL"}, o.symbol.begin());
  return o;
}

using NewOrderFrame = std::array<std::byte, Wire::frameSize<Wire::NewOrder>>;

NewOrderFrame frameOf(const Wire::NewOrder& order) {
  NewOrderFrame frame{};
  (void)Wire::encode(order, frame);
  return frame;
}

// Concatenated frames, for sending several in one write.
std::vector<std::byte> concat(std::initializer_list<NewOrderFrame> frames) {
  std::vector<std::byte> out;
  for (const auto& f : frames) out.insert(out.end(), f.begin(), f.end());
  return out;
}

class ServerTest : public ::testing::Test {
 protected:
  ServerTest() {
    EXPECT_TRUE(m_engine.addOrderBook(OrderBook{Symbol{"AAPL"}}).has_value());

    int fds[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0) {
      ADD_FAILURE() << "socketpair failed: " << std::strerror(errno);
      return;
    }
    m_client = Socket{fds[1]};
    m_server = std::jthread{[this, conn = Socket{fds[0]}]() mutable {
      m_reason = serveConnection(std::move(conn), m_session);
    }};
  }

  void send(std::span<const std::byte> bytes) {
    ASSERT_TRUE(Exchange::Net::Test::succeeded(sendAll(m_client, bytes)));
  }

  // Reads one whole reply frame (header first, then the body its length
  // names) and decodes it. nullopt, with a test failure, if the server closed
  // or sent something undecodable.
  std::optional<Wire::ServerMessage> readReply() {
    std::array<std::byte, kMaxFrameSize<Wire::ServerMessage>> buf{};
    const auto head =
        recvExact(m_client, std::span{buf}.first(sizeof(Wire::Header)));
    if (!head.has_value() || *head != sizeof(Wire::Header)) {
      ADD_FAILURE() << "connection closed before a reply arrived";
      return std::nullopt;
    }
    Wire::Header header;
    std::memcpy(&header, buf.data(), sizeof(header));
    if (header.length < sizeof(Wire::Header) || header.length > buf.size()) {
      ADD_FAILURE() << "reply has impossible length " << header.length;
      return std::nullopt;
    }
    const auto body = recvExact(
        m_client, std::span{buf}.subspan(sizeof(Wire::Header),
                                         header.length - sizeof(Wire::Header)));
    if (!body.has_value() || *body != header.length - sizeof(Wire::Header)) {
      ADD_FAILURE() << "connection closed mid-reply";
      return std::nullopt;
    }
    const auto decoded =
        Wire::decodeServerMessage(std::span{buf}.first(header.length));
    if (!decoded.has_value() || !decoded->has_value()) {
      ADD_FAILURE() << "server sent a reply the client can't decode";
      return std::nullopt;
    }
    return (*decoded)->message;
  }

  // True once the server has closed its end: recv reports EOF.
  bool serverClosed() {
    std::array<std::byte, 1> b{};
    const auto n = m_client.recv(b);
    return n.has_value() && *n == 0;
  }

  // Closes the client end, waits for the server, and returns why it stopped.
  CloseReason finish() {
    m_client = Socket{-1};
    if (m_server.joinable()) m_server.join();
    EXPECT_TRUE(m_reason.has_value()) << "server thread never returned";
    return m_reason.value_or(PeerClosed{});
  }

  std::size_t restingOrders() const {
    const auto book = m_engine.getOrderBook(Symbol{"AAPL"});
    if (!book.has_value()) return 0;
    std::size_t n = 0;
    for (const auto& level : book->get().buys()) n += level.orders.size();
    for (const auto& level : book->get().sells()) n += level.orders.size();
    return n;
  }

  // Declaration order is destruction order in reverse: the client closes
  // first, which lets the server's recv see EOF, so the jthread's join
  // (in its destructor) can't hang; the engine and session outlive the thread.
  MatchingEngine m_engine;
  Session m_session{m_engine};
  std::optional<CloseReason> m_reason;  // written by the server thread,
                                        // read only after join
  std::jthread m_server;
  Socket m_client{-1};
};

const Wire::Ack* asAck(const std::optional<Wire::ServerMessage>& m) {
  return m ? std::get_if<Wire::Ack>(&*m) : nullptr;
}
const Wire::Reject* asReject(const std::optional<Wire::ServerMessage>& m) {
  return m ? std::get_if<Wire::Reject>(&*m) : nullptr;
}

// --- happy path -------------------------------------------------------------

TEST_F(ServerTest, ValidOrderGetsAckThenCleanClose) {
  send(frameOf(newOrder(1)));
  const auto ackReply = readReply();

  const auto* ack = asAck(ackReply);
  ASSERT_NE(ack, nullptr);
  EXPECT_EQ(ack->clientOrderId, 1u);

  const CloseReason reason = finish();
  EXPECT_TRUE(std::holds_alternative<PeerClosed>(reason))
      << std::format("{}", reason);
  EXPECT_EQ(restingOrders(), 1u);
}

// A Reject is an answer, not a disconnect: the next order still gets through.
TEST_F(ServerTest, RejectKeepsTheConnectionOpen) {
  send(frameOf(newOrder(1, /*side=*/7)));
  const auto rejectReply = readReply();

  const auto* reject = asReject(rejectReply);
  ASSERT_NE(reject, nullptr);
  EXPECT_EQ(reject->clientOrderId, 1u);
  EXPECT_EQ(static_cast<RejectReason>(reject->reason),
            RejectReason::InvalidSide);

  send(frameOf(newOrder(2)));
  const auto ackReply = readReply();

  const auto* ack = asAck(ackReply);
  ASSERT_NE(ack, nullptr);
  EXPECT_EQ(ack->clientOrderId, 2u);

  EXPECT_TRUE(std::holds_alternative<PeerClosed>(finish()));
}

// One write carrying several frames: every one is answered, in order.
TEST_F(ServerTest, SeveralFramesInOneWriteAreAnsweredInOrder) {
  send(concat({frameOf(newOrder(1)), frameOf(newOrder(2, /*side=*/7)),
               frameOf(newOrder(3))}));

  const auto first = readReply();
  const auto second = readReply();
  const auto third = readReply();
  ASSERT_NE(asAck(first), nullptr);
  ASSERT_NE(asReject(second), nullptr);
  ASSERT_NE(asAck(third), nullptr);
  EXPECT_EQ(asAck(first)->clientOrderId, 1u);
  EXPECT_EQ(asReject(second)->clientOrderId, 2u);
  EXPECT_EQ(asAck(third)->clientOrderId, 3u);

  EXPECT_TRUE(std::holds_alternative<PeerClosed>(finish()));
}

// A frame trickling in a byte per write must still be reassembled into one
// message. The kernel may merge writes, so this can't force every split, but
// a server that's correct must pass whichever splits happen.
TEST_F(ServerTest, FrameArrivingByteByByteGetsExactlyOneReply) {
  const auto frame = frameOf(newOrder(1));
  for (std::size_t i = 0; i < frame.size(); ++i)
    send(std::span{frame}.subspan(i, 1));

  const auto ackReply = readReply();

  const auto* ack = asAck(ackReply);
  ASSERT_NE(ack, nullptr);
  EXPECT_EQ(ack->clientOrderId, 1u);

  // Exactly one: after closing, the server must have nothing else to say.
  EXPECT_TRUE(std::holds_alternative<PeerClosed>(finish()));
  EXPECT_EQ(restingOrders(), 1u);
}

// --- closing ----------------------------------------------------------------

// Per the spec, a malformed frame closes the connection with no Reject.
TEST_F(ServerTest, MalformedFrameClosesTheConnection) {
  auto bad = frameOf(newOrder(1));
  bad[kVersionOffset] = std::byte{2};
  send(bad);

  EXPECT_TRUE(serverClosed()) << "server sent bytes instead of closing";
  const CloseReason reason = finish();
  const auto* err = std::get_if<Wire::DecodeError>(&reason);
  ASSERT_NE(err, nullptr) << std::format("{}", reason);
  EXPECT_EQ(*err, Wire::DecodeError::BadVersion);
  EXPECT_EQ(restingOrders(), 0u);
}

// Frames before the bad one are still handled: the error ends the stream at
// that point, it doesn't discard what came first.
TEST_F(ServerTest, ValidFrameBeforeGarbageIsStillAnswered) {
  auto bad = frameOf(newOrder(2));
  bad[kVersionOffset] = std::byte{9};
  send(concat({frameOf(newOrder(1)), bad}));

  const auto ackReply = readReply();

  const auto* ack = asAck(ackReply);
  ASSERT_NE(ack, nullptr);
  EXPECT_EQ(ack->clientOrderId, 1u);
  EXPECT_TRUE(serverClosed());

  const CloseReason reason = finish();
  EXPECT_TRUE(std::holds_alternative<Wire::DecodeError>(reason))
      << std::format("{}", reason);
  EXPECT_EQ(restingOrders(), 1u);
}

// A client that disconnects partway through a frame is a normal close; the
// partial frame is dropped and never reaches the engine.
TEST_F(ServerTest, ClientClosingMidFrameIsAPeerClose) {
  const auto frame = frameOf(newOrder(1));
  send(std::span{frame}.first(10));

  const CloseReason reason = finish();
  EXPECT_TRUE(std::holds_alternative<PeerClosed>(reason))
      << std::format("{}", reason);
  EXPECT_EQ(restingOrders(), 0u);
}

TEST_F(ServerTest, ImmediateCloseIsAPeerClose) {
  EXPECT_TRUE(std::holds_alternative<PeerClosed>(finish()));
}

}  // namespace
