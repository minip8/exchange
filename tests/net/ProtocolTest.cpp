// Protocol.hpp: wire-format encoding, checked byte-for-byte against
// docs/PROTOCOL.md.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include "net/Protocol.hpp"

namespace {
using namespace Exchange::Net::Wire;

// Builds a std::array<std::byte, N> from integer literals, so the expected
// frames below can be written as hex.
template <typename... Ts>
constexpr std::array<std::byte, sizeof...(Ts)> bytes(Ts... vs) {
  return {static_cast<std::byte>(vs)...};
}

// Values chosen to be easy to spot in a hex dump: every byte of the id is
// distinct, so a byte-order or offset mistake shows up as a visible shuffle.
constexpr NewOrder kSampleOrder{
    .clientOrderId = 0x0102030405060708,
    .symbol = {'A', 'A', 'P', 'L'},
    .price = 100,
    .quantity = 50,
    .side = 1,  // sell
};

// Written by hand from the spec tables, not produced by encode(): a test that
// compares the encoder against its own output can't catch a layout mistake.
constexpr auto kSampleOrderFrame = bytes(
    // header
    0x2C, 0x00,  // length = 44
    0x01,        // type = NewOrder
    0x01,        // version = 1
    // body
    0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,  // clientOrderId
    0x41, 0x41, 0x50, 0x4C, 0x00, 0x00, 0x00, 0x00,  // symbol "AAPL"
    0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // price = 100
    0x32, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // quantity = 50
    0x01,                                            // side = sell
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00         // reserved
);
static_assert(kSampleOrderFrame.size() == frameSize<NewOrder>);

TEST(ProtocolTest, EncodeNewOrderMatchesSpecBytes) {
  std::array<std::byte, frameSize<NewOrder>> buf{};
  const std::size_t n = encode(kSampleOrder, buf);
  EXPECT_EQ(n, frameSize<NewOrder>);
  EXPECT_EQ(buf, kSampleOrderFrame);
}

// encode() must write exactly the bytes it reports and nothing past them,
// since callers will pack several frames back to back into one buffer.
TEST(ProtocolTest, EncodeNewOrderLeavesRestOfBufferUntouched) {
  constexpr auto kSentinel = std::byte{0xAA};
  std::array<std::byte, 64> buf;
  buf.fill(kSentinel);

  const std::size_t n = encode(kSampleOrder, buf);
  ASSERT_EQ(n, frameSize<NewOrder>);

  EXPECT_TRUE(std::ranges::equal(std::span{buf}.first(n), kSampleOrderFrame));
  EXPECT_TRUE(std::ranges::all_of(std::span{buf}.subspan(n),
                                  [](std::byte b) { return b == kSentinel; }));
}

// A too-small buffer is a precondition violation, not a runtime error: the
// span bounds check in encode() aborts, but only where libstdc++ assertions
// are compiled in (Debug). Release has no check to observe.
TEST(ProtocolDeathTest, EncodeNewOrderIntoTooSmallBufferAborts) {
#ifdef _GLIBCXX_ASSERTIONS
  std::array<std::byte, frameSize<NewOrder> - 1> buf{};
  EXPECT_DEATH((void)encode(kSampleOrder, buf), "Assertion");
#else
  GTEST_SKIP() << "needs _GLIBCXX_ASSERTIONS (Debug build)";
#endif
}

}  // namespace
