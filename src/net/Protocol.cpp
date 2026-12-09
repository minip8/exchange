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
template <typename T, typename Message>
DecodeResult<Message> decodeAs(const Header& header,
                               std::span<const std::byte> buffer) {
  if (header.length != frameSize<T>)
    return std::unexpected(DecodeError::BadLength);
  if (buffer.size() < frameSize<T>) return std::nullopt;

  T message;
  auto body = buffer.subspan<sizeof(Header), sizeof(T)>();
  std::memcpy(&message, body.data(), body.size());
  return Decoded<Message>{.message = message, .consumed = frameSize<T>};
}

template <typename Message>
DecodeResult<Message> decodeMessage(std::span<const std::byte> buffer) {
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
                    std::meta::dealias(^^Message)))) {
    using T = typename[:alternative:];
    if (header.type == T::kType) return decodeAs<T, Message>(header, buffer);
  }
#endif
#pragma GCC diagnostic pop
  return std::unexpected(DecodeError::UnknownType);
}
}  // namespace

DecodeResult<ClientMessage> decodeClientMessage(
    std::span<const std::byte> buffer) {
  return decodeMessage<ClientMessage>(buffer);
}

DecodeResult<ServerMessage> decodeServerMessage(
    std::span<const std::byte> buffer) {
  return decodeMessage<ServerMessage>(buffer);
}

}  // namespace Exchange::Net::Wire
