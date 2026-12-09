// Protocol.hpp: wire-format encoding and decoding, checked byte-for-byte
// against docs/PROTOCOL.md.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <utility>
#include <variant>

#include "NetTestSupport.hpp"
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

#ifndef NDEBUG
// The spec says senders write reserved bytes as zero; encode() trusts the
// caller for that and asserts it in Debug.
TEST(ProtocolDeathTest, EncodeNewOrderWithNonZeroReservedAborts) {
  NewOrder order = kSampleOrder;
  order.reserved[0] = 1;
  std::array<std::byte, frameSize<NewOrder>> buf{};
  EXPECT_DEATH((void)encode(order, buf), "Assertion");
}
#endif

// ---------------------------------------------------------------------------
// decodeClientMessage

// Header byte offsets, from the spec's header table.
constexpr std::size_t kLengthOffset = 0;  // u16, little-endian
constexpr std::size_t kTypeOffset = 2;
constexpr std::size_t kVersionOffset = 3;

// A copy of `frame` with one byte overwritten: the malformed-frame tests break
// exactly one thing about an otherwise valid frame.
template <std::size_t N>
constexpr std::array<std::byte, N> withByte(std::array<std::byte, N> frame,
                                            std::size_t index,
                                            std::uint8_t value) {
  frame[index] = std::byte{value};
  return frame;
}

// A copy of `frame` with its header length replaced.
template <std::size_t N>
constexpr std::array<std::byte, N> withLength(std::array<std::byte, N> frame,
                                              std::uint16_t length) {
  frame[kLengthOffset] = std::byte(length & 0xFF);
  frame[kLengthOffset + 1] = std::byte(length >> 8);
  return frame;
}

TEST(ProtocolTest, DecodeNewOrderRoundTripsSpecBytes) {
  const auto r = decodeClientMessage(kSampleOrderFrame);
  ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
  ASSERT_TRUE(r->has_value()) << "complete frame reported as incomplete";

  EXPECT_EQ((*r)->consumed, frameSize<NewOrder>);
  const auto* order = std::get_if<NewOrder>(&(*r)->message);
  ASSERT_NE(order, nullptr) << "decoded to the wrong message type";
  EXPECT_EQ(*order, kSampleOrder);
}

// Decoding is the inverse of encoding, independently of the hand-written
// bytes above.
TEST(ProtocolTest, DecodeOfEncodeIsIdentity) {
  std::array<std::byte, frameSize<NewOrder>> buf{};
  ASSERT_EQ(encode(kSampleOrder, buf), frameSize<NewOrder>);

  const auto r = decodeClientMessage(buf);
  ASSERT_TRUE(r.has_value() && r->has_value());
  const auto* order = std::get_if<NewOrder>(&(*r)->message);
  ASSERT_NE(order, nullptr);
  EXPECT_EQ(*order, kSampleOrder);
}

// Every strict prefix of a valid frame is "need more", not an error: this is
// what a partial recv() looks like.
TEST(ProtocolTest, DecodeEveryPrefixOfValidFrameNeedsMore) {
  for (std::size_t n = 0; n < kSampleOrderFrame.size(); ++n) {
    SCOPED_TRACE(std::format("prefix length {}", n));
    const auto r = decodeClientMessage(std::span{kSampleOrderFrame}.first(n));
    ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
    EXPECT_FALSE(r->has_value());
  }
}

// One recv() can return several frames; the caller walks them by `consumed`.
TEST(ProtocolTest, DecodeBackToBackFrames) {
  std::array<std::byte, 2 * kSampleOrderFrame.size()> buf{};
  std::ranges::copy(kSampleOrderFrame, buf.begin());
  std::ranges::copy(kSampleOrderFrame, buf.begin() + kSampleOrderFrame.size());

  std::span<const std::byte> rest{buf};
  for (int i = 0; i < 2; ++i) {
    SCOPED_TRACE(std::format("frame {}", i));
    const auto r = decodeClientMessage(rest);
    ASSERT_TRUE(r.has_value() && r->has_value());
    ASSERT_EQ((*r)->consumed, frameSize<NewOrder>);
    const auto* order = std::get_if<NewOrder>(&(*r)->message);
    ASSERT_NE(order, nullptr);
    EXPECT_EQ(*order, kSampleOrder);
    rest = rest.subspan((*r)->consumed);
  }
  EXPECT_TRUE(rest.empty());
}

// A complete frame followed by the start of the next: the first decodes, and
// what's left is "need more" until the rest arrives.
TEST(ProtocolTest, DecodeFrameFollowedByPartialFrame) {
  constexpr std::size_t kPartial = 10;
  std::array<std::byte, kSampleOrderFrame.size() + kPartial> buf{};
  std::ranges::copy(kSampleOrderFrame, buf.begin());
  std::ranges::copy(std::span{kSampleOrderFrame}.first(kPartial),
                    buf.begin() + kSampleOrderFrame.size());

  const auto first = decodeClientMessage(buf);
  ASSERT_TRUE(first.has_value() && first->has_value());
  ASSERT_EQ((*first)->consumed, frameSize<NewOrder>);

  const auto second =
      decodeClientMessage(std::span{buf}.subspan((*first)->consumed));
  ASSERT_TRUE(second.has_value());
  EXPECT_FALSE(second->has_value());
}

struct MalformedCase {
  const char* name;
  std::array<std::byte, frameSize<NewOrder>> frame;
  DecodeError expected;
};

const MalformedCase kMalformedCases[] = {
    {"version 0", withByte(kSampleOrderFrame, kVersionOffset, 0),
     DecodeError::BadVersion},
    {"version 2", withByte(kSampleOrderFrame, kVersionOffset, 2),
     DecodeError::BadVersion},
    {"type 0x00", withByte(kSampleOrderFrame, kTypeOffset, 0x00),
     DecodeError::UnknownType},
    {"type 0x7F", withByte(kSampleOrderFrame, kTypeOffset, 0x7F),
     DecodeError::UnknownType},
    // A server -> client type arriving from a client.
    {"type 0x81 (Ack)", withByte(kSampleOrderFrame, kTypeOffset, 0x81),
     DecodeError::UnknownType},
    {"length 0", withLength(kSampleOrderFrame, 0), DecodeError::BadLength},
    {"length 4 (header only)", withLength(kSampleOrderFrame, 4),
     DecodeError::BadLength},
    {"length 43", withLength(kSampleOrderFrame, 43), DecodeError::BadLength},
    {"length 45", withLength(kSampleOrderFrame, 45), DecodeError::BadLength},
    {"length 0xFFFF", withLength(kSampleOrderFrame, 0xFFFF),
     DecodeError::BadLength},
};

TEST(ProtocolTest, DecodeMalformedFrameFails) {
  for (const auto& c : kMalformedCases) {
    SCOPED_TRACE(c.name);
    const auto r = decodeClientMessage(c.frame);
    ASSERT_FALSE(r.has_value()) << "malformed frame was accepted";
    EXPECT_EQ(r.error(), c.expected);
  }
}

// A bad header is rejected as soon as the header is readable, without
// waiting for a body that may never make sense (e.g. length 0xFFFF).
TEST(ProtocolTest, DecodeMalformedHeaderFailsWithoutBody) {
  for (const auto& c : kMalformedCases) {
    SCOPED_TRACE(c.name);
    const auto r =
        decodeClientMessage(std::span{c.frame}.first(sizeof(Header)));
    ASSERT_FALSE(r.has_value()) << "waited for the body of a bad header";
    EXPECT_EQ(r.error(), c.expected);
  }
}

// Field values are validation's job, not the decoder's: a well-formed frame
// with a nonsense side or zero quantity still decodes, so the server can
// answer it with a Reject instead of closing the connection.
TEST(ProtocolTest, DecodeDoesNotValidateFieldValues) {
  NewOrder odd = kSampleOrder;
  odd.side = 7;
  odd.quantity = 0;
  odd.price = 0;
  std::array<std::byte, frameSize<NewOrder>> buf{};
  ASSERT_EQ(encode(odd, buf), frameSize<NewOrder>);

  const auto r = decodeClientMessage(buf);
  ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
  ASSERT_TRUE(r->has_value());
  const auto* order = std::get_if<NewOrder>(&(*r)->message);
  ASSERT_NE(order, nullptr);
  EXPECT_EQ(*order, odd);
}

// The spec says receivers ignore reserved bytes, so nonzero ones must not
// make a frame malformed.
TEST(ProtocolTest, DecodeAcceptsNonZeroReservedBytes) {
  constexpr std::size_t kFirstReserved =
      sizeof(Header) + offsetof(NewOrder, reserved);
  const auto frame = withByte(kSampleOrderFrame, kFirstReserved, 0xFF);

  const auto r = decodeClientMessage(frame);
  ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
  EXPECT_TRUE(r->has_value());
}

TEST(ProtocolTest, DecodeErrorFormatsAsName) {
  EXPECT_EQ(std::format("{}", DecodeError::BadVersion), "BadVersion");
  EXPECT_EQ(std::format("{}", DecodeError::UnknownType), "UnknownType");
  EXPECT_EQ(std::format("{}", DecodeError::BadLength), "BadLength");
}

// ---------------------------------------------------------------------------
// Server -> client messages: Ack and Reject

// Distinct from the client order id, so a swapped field is visible.
constexpr Ack kSampleAck{
    .clientOrderId = 0x0102030405060708,
    .orderId = 0x1112131415161718,
};

constexpr auto kSampleAckFrame = bytes(
    // header
    0x14, 0x00,  // length = 20
    0x81,        // type = Ack
    0x01,        // version = 1
    // body
    0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,  // clientOrderId
    0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11   // orderId
);
static_assert(kSampleAckFrame.size() == frameSize<Ack>);

constexpr Reject kSampleReject{
    .clientOrderId = 0x0102030405060708,
    .reason = static_cast<std::uint8_t>(RejectReason::InvalidSide),
};

constexpr auto kSampleRejectFrame = bytes(
    // header
    0x14, 0x00,  // length = 20
    0x82,        // type = Reject
    0x01,        // version = 1
    // body
    0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,  // clientOrderId
    0x03,                                            // reason = InvalidSide
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00         // reserved
);
static_assert(kSampleRejectFrame.size() == frameSize<Reject>);

TEST(ProtocolTest, EncodeAckMatchesSpecBytes) {
  std::array<std::byte, frameSize<Ack>> buf{};
  EXPECT_EQ(encode(kSampleAck, buf), frameSize<Ack>);
  EXPECT_EQ(buf, kSampleAckFrame);
}

TEST(ProtocolTest, EncodeRejectMatchesSpecBytes) {
  std::array<std::byte, frameSize<Reject>> buf{};
  EXPECT_EQ(encode(kSampleReject, buf), frameSize<Reject>);
  EXPECT_EQ(buf, kSampleRejectFrame);
}

#ifndef NDEBUG
TEST(ProtocolDeathTest, EncodeRejectWithNonZeroReservedAborts) {
  Reject reject = kSampleReject;
  reject.reserved[6] = 1;
  std::array<std::byte, frameSize<Reject>> buf{};
  EXPECT_DEATH((void)encode(reject, buf), "Assertion");
}
#endif

TEST(ProtocolTest, DecodeServerMessageRoundTripsAck) {
  const auto r = decodeServerMessage(kSampleAckFrame);
  ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
  ASSERT_TRUE(r->has_value()) << "complete frame reported as incomplete";
  EXPECT_EQ((*r)->consumed, frameSize<Ack>);

  const auto* ack = std::get_if<Ack>(&(*r)->message);
  ASSERT_NE(ack, nullptr) << "decoded to the wrong message type";
  EXPECT_EQ(ack->clientOrderId, kSampleAck.clientOrderId);
  EXPECT_EQ(ack->orderId, kSampleAck.orderId);
}

TEST(ProtocolTest, DecodeServerMessageRoundTripsReject) {
  const auto r = decodeServerMessage(kSampleRejectFrame);
  ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
  ASSERT_TRUE(r->has_value()) << "complete frame reported as incomplete";
  EXPECT_EQ((*r)->consumed, frameSize<Reject>);

  const auto* reject = std::get_if<Reject>(&(*r)->message);
  ASSERT_NE(reject, nullptr) << "decoded to the wrong message type";
  EXPECT_EQ(reject->clientOrderId, kSampleReject.clientOrderId);
  EXPECT_EQ(reject->reason, kSampleReject.reason);
}

// With two alternatives the dispatch actually has to choose: an Ack then a
// Reject in one buffer must come out as exactly that, in that order.
TEST(ProtocolTest, DecodeServerMessageBackToBackAckThenReject) {
  std::array<std::byte, frameSize<Ack> + frameSize<Reject>> buf{};
  std::ranges::copy(kSampleAckFrame, buf.begin());
  std::ranges::copy(kSampleRejectFrame, buf.begin() + kSampleAckFrame.size());

  const auto first = decodeServerMessage(buf);
  ASSERT_TRUE(first.has_value() && first->has_value());
  EXPECT_NE(std::get_if<Ack>(&(*first)->message), nullptr);

  const auto second =
      decodeServerMessage(std::span{buf}.subspan((*first)->consumed));
  ASSERT_TRUE(second.has_value() && second->has_value());
  EXPECT_NE(std::get_if<Reject>(&(*second)->message), nullptr);
  EXPECT_EQ((*first)->consumed + (*second)->consumed, buf.size());
}

TEST(ProtocolTest, DecodeServerMessageEveryPrefixNeedsMore) {
  for (std::size_t n = 0; n < kSampleAckFrame.size(); ++n) {
    SCOPED_TRACE(std::format("prefix length {}", n));
    const auto r = decodeServerMessage(std::span{kSampleAckFrame}.first(n));
    ASSERT_TRUE(r.has_value()) << std::format("{}", r.error());
    EXPECT_FALSE(r->has_value());
  }
}

// Ack's type with NewOrder's length: the length is checked against the type
// the header names, not against any known size.
TEST(ProtocolTest, DecodeServerMessageWrongLengthForTypeFails) {
  const auto frame = withLength(kSampleAckFrame, frameSize<NewOrder>);
  const auto r = decodeServerMessage(frame);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), DecodeError::BadLength);
}

// Each side only accepts what it should receive: a message sent in the wrong
// direction is an unknown type to that decoder.
TEST(ProtocolTest, ClientDecoderRejectsServerMessages) {
  for (const auto& [name, frame] :
       {std::pair{"Ack", std::span<const std::byte>{kSampleAckFrame}},
        std::pair{"Reject", std::span<const std::byte>{kSampleRejectFrame}}}) {
    SCOPED_TRACE(name);
    const auto r = decodeClientMessage(frame);
    ASSERT_FALSE(r.has_value()) << "client decoder accepted a server message";
    EXPECT_EQ(r.error(), DecodeError::UnknownType);
  }
}

TEST(ProtocolTest, ServerDecoderRejectsClientMessages) {
  const auto r = decodeServerMessage(kSampleOrderFrame);
  ASSERT_FALSE(r.has_value()) << "server decoder accepted a NewOrder";
  EXPECT_EQ(r.error(), DecodeError::UnknownType);
}

}  // namespace
