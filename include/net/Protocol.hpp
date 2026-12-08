#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace Exchange::Net::Wire {

inline constexpr std::uint8_t kVersion = 1;

static_assert(std::endian::native == std::endian::little);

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
};
static_assert(sizeof(NewOrder) == 40);
static_assert(std::has_unique_object_representations_v<NewOrder>);
static_assert(offsetof(NewOrder, clientOrderId) == 0);
static_assert(offsetof(NewOrder, symbol) == 8);
static_assert(offsetof(NewOrder, price) == 16);
static_assert(offsetof(NewOrder, quantity) == 24);
static_assert(offsetof(NewOrder, side) == 32);
static_assert(offsetof(NewOrder, reserved) == 33);

template <typename T>
constexpr std::uint16_t frameSize{sizeof(T) + sizeof(Header)};

/*
 * bytes in buffer >= frameSize<NewOrder>
 */
std::size_t encode(const NewOrder& order, std::span<std::byte> buffer);
}  // namespace Exchange::Net::Wire
