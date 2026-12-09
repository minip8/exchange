// Validate.hpp: Wire::NewOrder -> domain types, checked against the field
// rules and check order in docs/PROTOCOL.md.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <string_view>

#include "NetTestSupport.hpp"
#include "net/Protocol.hpp"
#include "net/Validate.hpp"
#include "types/OrderSide.hpp"
#include "types/Symbol.hpp"

namespace {
using namespace Exchange::Net;
using Exchange::Types::OrderSide;
using Exchange::Types::Symbol;
using Wire::RejectReason;

// Wire values are fixed by the spec, not by the C++ enums that carry them.
// These fail to compile if either side drifts.
static_assert(Wire::kSideBuy == 0);
static_assert(Wire::kSideSell == 1);
static_assert(static_cast<int>(RejectReason::UnknownSymbol) == 1);
static_assert(static_cast<int>(RejectReason::InvalidSymbol) == 2);
static_assert(static_cast<int>(RejectReason::InvalidSide) == 3);
static_assert(static_cast<int>(RejectReason::InvalidQuantity) == 4);
static_assert(static_cast<int>(RejectReason::InvalidPrice) == 5);
static_assert(static_cast<int>(RejectReason::OrderNotFound) == 6);
static_assert(static_cast<int>(RejectReason::NotOwner) == 7);

// The 8 symbol bytes exactly as they would arrive on the wire. Takes a
// string_view so tests can embed '\0' (e.g. {"AAPL\0XYZ", 8}); anything past
// sv.size() stays zero.
std::array<char, 8> symbolBytes(std::string_view sv) {
  std::array<char, 8> out{};
  std::ranges::copy(sv.substr(0, out.size()), out.begin());
  return out;
}

// A valid order; each test breaks one thing about it.
Wire::NewOrder validOrder() {
  return {
      .clientOrderId = 42,
      .symbol = symbolBytes("AAPL"),
      .price = 100,
      .quantity = 50,
      .side = Wire::kSideSell,
  };
}

Wire::NewOrder withSymbol(std::string_view sv) {
  Wire::NewOrder o = validOrder();
  o.symbol = symbolBytes(sv);
  return o;
}

// --- accepted orders --------------------------------------------------------

TEST(ValidateTest, ValidOrderConvertsEveryField) {
  const auto r = validate(validOrder());
  ASSERT_TRUE(r.has_value()) << ::testing::PrintToString(r.error());

  EXPECT_EQ(r->clientOrderId, 42u);
  EXPECT_EQ(r->symbol.view(), "AAPL");
  EXPECT_EQ(r->side, OrderSide::Sell);
  EXPECT_EQ(r->price.value, 100u);
  EXPECT_EQ(r->quantity.value, 50u);
}

// Pinned separately because swapping buy and sell is an easy mistake that the
// valid-order test (which only uses sell) can't see.
TEST(ValidateTest, SideZeroIsBuyAndOneIsSell) {
  Wire::NewOrder buy = validOrder();
  buy.side = 0;
  const auto b = validate(buy);
  ASSERT_TRUE(b.has_value()) << ::testing::PrintToString(b.error());
  EXPECT_EQ(b->side, OrderSide::Buy);

  Wire::NewOrder sell = validOrder();
  sell.side = 1;
  const auto s = validate(sell);
  ASSERT_TRUE(s.has_value()) << ::testing::PrintToString(s.error());
  EXPECT_EQ(s->side, OrderSide::Sell);
}

// clientOrderId is opaque to the exchange: any value passes through.
TEST(ValidateTest, ClientOrderIdPassesThroughUnchecked) {
  for (const std::uint64_t id :
       {std::uint64_t{0}, std::numeric_limits<std::uint64_t>::max()}) {
    SCOPED_TRACE(id);
    Wire::NewOrder o = validOrder();
    o.clientOrderId = id;
    const auto r = validate(o);
    ASSERT_TRUE(r.has_value()) << ::testing::PrintToString(r.error());
    EXPECT_EQ(r->clientOrderId, id);
  }
}

TEST(ValidateTest, ExtremePriceAndQuantityAreAccepted) {
  Wire::NewOrder o = validOrder();
  o.price = std::numeric_limits<std::uint64_t>::max();
  o.quantity = std::numeric_limits<std::uint64_t>::max();
  const auto r = validate(o);
  ASSERT_TRUE(r.has_value()) << ::testing::PrintToString(r.error());
  EXPECT_EQ(r->price.value, o.price);
  EXPECT_EQ(r->quantity.value, o.quantity);
}

// The spec says receivers ignore reserved bytes.
TEST(ValidateTest, NonZeroReservedBytesAreIgnored) {
  Wire::NewOrder o = validOrder();
  o.reserved.fill(0xFF);
  EXPECT_TRUE(validate(o).has_value());
}

// --- symbol -----------------------------------------------------------------

TEST(ValidateTest, SymbolOfEveryLengthFromOneToEightIsAccepted) {
  constexpr std::string_view kFull = "ABCDEFGH";
  for (std::size_t n = 1; n <= kFull.size(); ++n) {
    const std::string_view ticker = kFull.substr(0, n);
    SCOPED_TRACE(ticker);
    const auto r = validate(withSymbol(ticker));
    ASSERT_TRUE(r.has_value()) << ::testing::PrintToString(r.error());
    EXPECT_EQ(r->symbol.view(), ticker);
  }
}

// The point of the zero-padding rule: a validated symbol must be the same
// Symbol the exchange registered its book under, or resolve() can't find it.
// Symbol's == and hash both depend on the padding being zero.
TEST(ValidateTest, ValidatedSymbolEqualsAndHashesLikeTheRegisteredOne) {
  const auto r = validate(withSymbol("AAPL"));
  ASSERT_TRUE(r.has_value()) << ::testing::PrintToString(r.error());

  const Symbol registered{"AAPL"};
  EXPECT_EQ(r->symbol, registered);
  EXPECT_EQ(std::hash<Symbol>{}(r->symbol), std::hash<Symbol>{}(registered));
}

TEST(ValidateTest, MalformedSymbolsAreRejected) {
  struct Case {
    const char* name;
    std::string_view bytes;
  };
  const Case cases[] = {
      {"empty", {"\0\0\0\0\0\0\0\0", 8}},
      {"empty with trailing bytes", {"\0AAPL\0\0\0", 8}},
      {"garbage after terminator", {"AAPL\0XYZ", 8}},
      {"one byte in the last slot", {"AAPL\0\0\0X", 8}},
      {"one byte right after terminator", {"A\0B\0\0\0\0\0", 8}},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const auto r = validate(withSymbol(c.bytes));
    ASSERT_FALSE(r.has_value()) << "accepted as " << r->symbol.view();
    EXPECT_EQ(r.error(), RejectReason::InvalidSymbol);
  }
}

// --- side, quantity, price --------------------------------------------------

TEST(ValidateTest, SideOtherThanZeroOrOneIsRejected) {
  for (const std::uint8_t side :
       std::array<std::uint8_t, 4>{2, 7, 0x80, 0xFF}) {
    SCOPED_TRACE(static_cast<int>(side));
    Wire::NewOrder o = validOrder();
    o.side = side;
    const auto r = validate(o);
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error(), RejectReason::InvalidSide);
  }
}

TEST(ValidateTest, ZeroQuantityIsRejected) {
  Wire::NewOrder o = validOrder();
  o.quantity = 0;
  const auto r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidQuantity);
}

TEST(ValidateTest, ZeroPriceIsRejected) {
  Wire::NewOrder o = validOrder();
  o.price = 0;
  const auto r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidPrice);
}

// --- check order ------------------------------------------------------------

// An order with several problems gets the first reason in the spec's check
// order: symbol, side, quantity, price. Each step fixes the problem the
// previous step reported, so the next one in line must surface.
TEST(ValidateTest, SeveralProblemsReportTheFirstInSpecOrder) {
  Wire::NewOrder o = validOrder();
  o.symbol = symbolBytes({"AAPL\0XYZ", 8});
  o.side = 9;
  o.quantity = 0;
  o.price = 0;

  auto r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidSymbol);

  o.symbol = symbolBytes("AAPL");
  r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidSide);

  o.side = Wire::kSideBuy;
  r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidQuantity);

  o.quantity = 1;
  r = validate(o);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), RejectReason::InvalidPrice);

  o.price = 1;
  EXPECT_TRUE(validate(o).has_value());
}

}  // namespace
