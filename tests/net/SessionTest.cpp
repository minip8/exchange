// Session.hpp: NewOrder in, Ack/Reject out, against a real MatchingEngine.
// These test the session's behaviour (what it replies, what it asks the engine
// to do), not the engine's matching, which flash1 gates.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <variant>

#include "NetTestSupport.hpp"
#include "engine/MatchingEngine.hpp"
#include "engine/OrderBook.hpp"
#include "net/Protocol.hpp"
#include "net/Session.hpp"
#include "types/OrderId.hpp"
#include "types/Symbol.hpp"

namespace {
using namespace Exchange::Net;
using Exchange::Engine::MatchingEngine;
using Exchange::Engine::OrderBook;
using Exchange::Types::OrderId;
using Exchange::Types::Symbol;
using Wire::RejectReason;

std::array<char, 8> symbolBytes(std::string_view sv) {
  std::array<char, 8> out{};
  std::ranges::copy(sv.substr(0, out.size()), out.begin());
  return out;
}

// A valid order on `symbol`; tests change one field from here.
Wire::NewOrder newOrder(std::uint64_t clientOrderId,
                        std::string_view symbol = "AAPL",
                        std::uint8_t side = Wire::kSideBuy,
                        std::uint64_t price = 100,
                        std::uint64_t quantity = 10) {
  return {
      .clientOrderId = clientOrderId,
      .symbol = symbolBytes(symbol),
      .price = price,
      .quantity = quantity,
      .side = side,
  };
}

// What a reply was, for failure messages: "Ack{1, 42}" / "Reject{1,
// InvalidSide}".
std::string describe(const Wire::ServerMessage& m) {
  if (const auto* ack = std::get_if<Wire::Ack>(&m))
    return std::format("Ack{{{}, {}}}", ack->clientOrderId, ack->orderId);
  const auto& reject = std::get<Wire::Reject>(m);
  return std::format(
      "Reject{{{}, {}}}", reject.clientOrderId,
      ::testing::PrintToString(static_cast<RejectReason>(reject.reason)));
}

class SessionTest : public ::testing::Test {
 protected:
  SessionTest() {
    for (const char* ticker : {"AAPL", "MSFT"}) {
      const auto id = m_engine.addOrderBook(OrderBook{Symbol{ticker}});
      EXPECT_TRUE(id.has_value()) << "failed to register " << ticker;
    }
  }

  // Orders resting on both sides of `ticker`'s book, read straight from the
  // engine rather than through anything the session reports.
  std::size_t restingOrders(std::string_view ticker) const {
    const auto book = m_engine.getOrderBook(Symbol{ticker});
    EXPECT_TRUE(book.has_value()) << ticker << " is not registered";
    if (!book.has_value()) return 0;
    std::size_t n = 0;
    for (const auto& level : book->get().buys()) n += level.orders.size();
    for (const auto& level : book->get().sells()) n += level.orders.size();
    return n;
  }

  MatchingEngine m_engine;
  Session m_session{m_engine};
};

// --- accepted orders --------------------------------------------------------

TEST_F(SessionTest, ValidOrderIsAckedAndRests) {
  const auto reply = m_session.handle(newOrder(1001));
  const auto* ack = std::get_if<Wire::Ack>(&reply);
  ASSERT_NE(ack, nullptr) << describe(reply);

  EXPECT_EQ(ack->clientOrderId, 1001u);
  EXPECT_EQ(restingOrders("AAPL"), 1u);
}

// The orderId in an Ack must name the order the engine actually holds:
// it's what the client will later Cancel by. Checked through the engine, not
// the session, by removing that id and comparing what comes back.
TEST_F(SessionTest, AckedOrderIdIsTheEnginesId) {
  const auto reply = m_session.handle(
      newOrder(1, "AAPL", Wire::kSideSell, /*price=*/123, /*quantity=*/7));
  const auto* ack = std::get_if<Wire::Ack>(&reply);
  ASSERT_NE(ack, nullptr) << describe(reply);

  const auto removed = m_engine.removeOrder(OrderId{ack->orderId});
  ASSERT_TRUE(removed.has_value()) << "Ack named an order the engine lacks";
  EXPECT_EQ(removed->price.value, 123u);
  EXPECT_EQ(removed->quantity.value, 7u);
  EXPECT_EQ(removed->side, Exchange::Types::OrderSide::Sell);
}

TEST_F(SessionTest, EachOrderGetsADistinctOrderId) {
  const auto first = m_session.handle(newOrder(1));
  const auto second = m_session.handle(newOrder(2));
  const auto* a = std::get_if<Wire::Ack>(&first);
  const auto* b = std::get_if<Wire::Ack>(&second);
  ASSERT_NE(a, nullptr) << describe(first);
  ASSERT_NE(b, nullptr) << describe(second);
  EXPECT_NE(a->orderId, b->orderId);
}

// The symbol picks the book: an MSFT order must land in MSFT, not AAPL.
TEST_F(SessionTest, OrderRestsInTheBookItsSymbolNames) {
  const auto reply = m_session.handle(newOrder(1, "MSFT"));
  ASSERT_TRUE(std::holds_alternative<Wire::Ack>(reply)) << describe(reply);
  EXPECT_EQ(restingOrders("MSFT"), 1u);
  EXPECT_EQ(restingOrders("AAPL"), 0u);
}

// Fills aren't reported yet, but a match must not change the replies: both
// sides are acked, and the book is empty afterwards because they traded.
TEST_F(SessionTest, CrossingOrdersAreBothAcked) {
  const auto buy = m_session.handle(
      newOrder(1, "AAPL", Wire::kSideBuy, /*price=*/100, /*quantity=*/10));
  const auto sell = m_session.handle(
      newOrder(2, "AAPL", Wire::kSideSell, /*price=*/100, /*quantity=*/10));

  const auto* buyAck = std::get_if<Wire::Ack>(&buy);
  const auto* sellAck = std::get_if<Wire::Ack>(&sell);
  ASSERT_NE(buyAck, nullptr) << describe(buy);
  ASSERT_NE(sellAck, nullptr) << describe(sell);
  EXPECT_EQ(buyAck->clientOrderId, 1u);
  EXPECT_EQ(sellAck->clientOrderId, 2u);
  EXPECT_NE(buyAck->orderId, sellAck->orderId);
  EXPECT_EQ(restingOrders("AAPL"), 0u) << "orders crossed but didn't trade";
}

// --- rejected orders --------------------------------------------------------

// Validation failures come back as a Reject carrying the validation reason
// and the client's id, and never reach the engine.
TEST_F(SessionTest, InvalidOrderIsRejectedAndNeverReachesTheEngine) {
  struct Case {
    const char* name;
    Wire::NewOrder order;
    RejectReason expected;
  };
  const Case cases[] = {
      {"malformed symbol", newOrder(11, std::string_view{"AAPL\0XYZ", 8}),
       RejectReason::InvalidSymbol},
      {"bad side", newOrder(12, "AAPL", /*side=*/7), RejectReason::InvalidSide},
      {"zero quantity",
       newOrder(13, "AAPL", Wire::kSideBuy, /*price=*/100, /*quantity=*/0),
       RejectReason::InvalidQuantity},
      {"zero price",
       newOrder(14, "AAPL", Wire::kSideBuy, /*price=*/0, /*quantity=*/10),
       RejectReason::InvalidPrice},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const auto reply = m_session.handle(c.order);
    const auto* reject = std::get_if<Wire::Reject>(&reply);
    ASSERT_NE(reject, nullptr) << describe(reply);
    EXPECT_EQ(reject->clientOrderId, c.order.clientOrderId);
    EXPECT_EQ(static_cast<RejectReason>(reject->reason), c.expected);
  }
  EXPECT_EQ(restingOrders("AAPL"), 0u);
}

// Well-formed but not listed: this one is found by the engine, not by
// validation, so it exercises the EngineError -> RejectReason mapping.
TEST_F(SessionTest, UnlistedSymbolIsRejectedAsUnknown) {
  const auto reply = m_session.handle(newOrder(21, "TSLA"));
  const auto* reject = std::get_if<Wire::Reject>(&reply);
  ASSERT_NE(reject, nullptr) << describe(reply);
  EXPECT_EQ(reject->clientOrderId, 21u);
  EXPECT_EQ(static_cast<RejectReason>(reject->reason),
            RejectReason::UnknownSymbol);
  EXPECT_EQ(restingOrders("AAPL"), 0u);
  EXPECT_EQ(restingOrders("MSFT"), 0u);
}

// A rejected order leaves the session usable: the next good order is acked.
TEST_F(SessionTest, RejectDoesNotAffectLaterOrders) {
  const auto bad = m_session.handle(newOrder(31, "AAPL", /*side=*/9));
  ASSERT_TRUE(std::holds_alternative<Wire::Reject>(bad)) << describe(bad);

  const auto good = m_session.handle(newOrder(32));
  const auto* ack = std::get_if<Wire::Ack>(&good);
  ASSERT_NE(ack, nullptr) << describe(good);
  EXPECT_EQ(ack->clientOrderId, 32u);
  EXPECT_EQ(restingOrders("AAPL"), 1u);
}

}  // namespace
