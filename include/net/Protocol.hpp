#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>

#include "utility/EnumToString.hpp"

namespace Exchange::Net::Wire {

inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::uint8_t kSideBuy = 0;
inline constexpr std::uint8_t kSideSell = 1;

static_assert(std::endian::native == std::endian::little);

/*
 * one of these errors means the caller should close the connection
 */
enum class DecodeError : std::uint8_t {
  BadVersion,
  UnknownType,  // also includes the wrong direction (i.e. server to client)
  BadLength,
};

enum class RejectReason : std::uint8_t {
  UnknownSymbol = 1,
  InvalidSymbol,
  InvalidSide,
  InvalidQuantity,
  InvalidPrice,
  OrderNotFound,
  NotOwner
};

struct Header {
  std::uint16_t length{};
  std::uint8_t type{};
  std::uint8_t version{};
};
static_assert(sizeof(Header) == 4);
static_assert(std::has_unique_object_representations_v<Header>);
static_assert(offsetof(Header, length) == 0);
static_assert(offsetof(Header, type) == 2);
static_assert(offsetof(Header, version) == 3);

struct NewOrder {
  static constexpr std::uint8_t kType = 0x01;
  std::uint64_t clientOrderId{};
  std::array<char, 8> symbol{};
  std::uint64_t price{};
  std::uint64_t quantity{};
  std::uint8_t side{};
  std::array<std::uint8_t, 7> reserved{};

  friend bool operator==(const NewOrder&, const NewOrder&) = default;
};
static_assert(sizeof(NewOrder) == 40);
static_assert(std::has_unique_object_representations_v<NewOrder>);
static_assert(offsetof(NewOrder, clientOrderId) == 0);
static_assert(offsetof(NewOrder, symbol) == 8);
static_assert(offsetof(NewOrder, price) == 16);
static_assert(offsetof(NewOrder, quantity) == 24);
static_assert(offsetof(NewOrder, side) == 32);
static_assert(offsetof(NewOrder, reserved) == 33);

struct Ack {
  static constexpr std::uint8_t kType = 0x81;
  std::uint64_t clientOrderId{};
  std::uint64_t orderId{};
};
static_assert(sizeof(Ack) == 16);
static_assert(std::has_unique_object_representations_v<Ack>);
static_assert(offsetof(Ack, clientOrderId) == 0);
static_assert(offsetof(Ack, orderId) == 8);

struct Reject {
  static constexpr std::uint8_t kType = 0x82;
  std::uint64_t clientOrderId{};
  std::uint8_t reason{};
  std::array<std::uint8_t, 7> reserved{};
};
static_assert(sizeof(Reject) == 16);
static_assert(std::has_unique_object_representations_v<Reject>);
static_assert(offsetof(Reject, clientOrderId) == 0);
static_assert(offsetof(Reject, reason) == 8);
static_assert(offsetof(Reject, reserved) == 9);
static_assert(
    std::is_same_v<std::underlying_type_t<RejectReason>, std::uint8_t>);

template <typename T>
inline constexpr std::uint16_t frameSize{sizeof(T) + sizeof(Header)};
static_assert(frameSize<NewOrder> == 44);
static_assert(frameSize<Ack> == 20);
static_assert(frameSize<Reject> == 20);

template <typename T>
concept WireMessage =
    requires { T::kType; } && std::has_unique_object_representations_v<T>;

/*
 * bytes in buffer >= frameSize<T>
 */
template <typename T>
  requires WireMessage<T>
[[nodiscard]] std::size_t encode(const T& message,
                                 std::span<std::byte> buffer) {
  if constexpr (requires { message.reserved; })
    assert(
        std::ranges::all_of(message.reserved, [](auto x) { return x == 0; }));
  auto frame = buffer.first<frameSize<T>>();
  auto headerSpan = frame.template first<sizeof(Header)>();
  auto bodySpan = frame.template subspan<sizeof(Header)>();
  Header header{.length = frameSize<T>, .type = T::kType, .version = kVersion};
  std::memcpy(headerSpan.data(), &header, sizeof(header));
  std::memcpy(bodySpan.data(), &message, sizeof(message));
  return frameSize<T>;
}

/*
 * the set of message types that we can receive from the client
 */
using ClientMessage = std::variant<NewOrder>;

/*
 * the set of message types that we send from the server
 */
using ServerMessage = std::variant<Ack, Reject>;

template <typename Message>
struct Decoded {
  Message message{};
  std::size_t consumed{};
};

template <typename Message>
using DecodeResult =
    std::expected<std::optional<Decoded<Message>>, DecodeError>;

/*
 * buffer is received bytes so far
 */
[[nodiscard]] DecodeResult<ClientMessage> decodeClientMessage(
    std::span<const std::byte> buffer);

[[nodiscard]] DecodeResult<ServerMessage> decodeServerMessage(
    std::span<const std::byte> buffer);
}  // namespace Exchange::Net::Wire

template <>
struct std::formatter<Exchange::Net::Wire::DecodeError> {
  template <typename ParseContext>
  constexpr auto parse(ParseContext& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for DecodeError");
    return it;
  }

  template <typename FormatContext>
  auto format(Exchange::Net::Wire::DecodeError e, FormatContext& ctx) const {
    return std::format_to(ctx.out(), "{}", enum_to_string(e));
  }
};
