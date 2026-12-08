#include "net/Protocol.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <expected>
#include <optional>

#ifndef __clangd__
#include <meta>
#endif

namespace Exchange::Net::Wire {

namespace {
/*
 * decodes a frame with supposed message of type T
 */
template <typename T>
std::expected<std::optional<Decoded>, DecodeError> decodeAs(
    const Header& header, std::span<const std::byte> buffer) {
  if (header.length != frameSize<T>)
    return std::unexpected(DecodeError::BadLength);
  if (buffer.size() < frameSize<T>) return std::nullopt;

  T message;
  auto body = buffer.subspan<sizeof(Header), sizeof(T)>();
  std::memcpy(&message, body.data(), body.size());
  return Decoded{.message = message, .consumed = frameSize<T>};
}
}  // namespace

std::size_t encode(const NewOrder& order, std::span<std::byte> buffer) {
  assert(std::ranges::all_of(order.reserved, [](auto x) { return x == 0; }));
  auto frame = buffer.first<frameSize<NewOrder>>();
  auto headerSpan = frame.first<sizeof(Header)>();
  auto orderSpan = frame.subspan<sizeof(Header)>();
  Header header{.length = frameSize<NewOrder>,
                .type = NewOrder::kType,
                .version = kVersion};
  std::memcpy(headerSpan.data(), &header, sizeof(header));
  std::memcpy(orderSpan.data(), &order, sizeof(order));
  return frameSize<NewOrder>;
}

std::expected<std::optional<Decoded>, DecodeError> decodeClientMessage(
    std::span<const std::byte> buffer) {
  if (buffer.size() < sizeof(Header)) return std::nullopt;

  Header header;
  std::memcpy(&header, buffer.data(), sizeof(header));
  if (header.version != kVersion)
    return std::unexpected(DecodeError::BadVersion);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#ifndef __clangd__
  template for (constexpr auto alternative :
                std::define_static_array(std::meta::template_arguments_of(
                    std::meta::dealias(^^ClientMessage)))) {
    using T = typename[:alternative:];
    if (header.type == T::kType) return decodeAs<T>(header, buffer);
  }
#endif
#pragma GCC diagnostic pop
  return std::unexpected(DecodeError::UnknownType);
}

}  // namespace Exchange::Net::Wire
