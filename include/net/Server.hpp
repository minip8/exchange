#pragma once

#include <algorithm>
#include <cstddef>
#include <format>
#include <type_traits>
#include <variant>

#include "net/NetError.hpp"
#include "net/Protocol.hpp"
#include "net/Session.hpp"
#include "net/Socket.hpp"

namespace Exchange::Net {
struct PeerClosed {};

template <typename>
constexpr std::size_t kMaxFrameSize = 0;
template <typename... Ts>
constexpr std::size_t kMaxFrameSize<std::variant<Ts...>> =
    std::max({std::size_t{Wire::frameSize<Ts>}...});

inline constexpr std::size_t kRecvBufferSize = 4096;
static_assert(kRecvBufferSize >= kMaxFrameSize<Wire::ClientMessage>,
              "receive buffer size too small for Wire::ClientMessage");
static_assert(kRecvBufferSize >= kMaxFrameSize<Wire::ServerMessage>,
              "receive buffer size too small for Wire::ServerMessage");

using CloseReason = std::variant<PeerClosed, Wire::DecodeError, NetError>;

[[nodiscard]] CloseReason serveConnection(Socket conn, Session& session);
}  // namespace Exchange::Net

template <>
struct std::formatter<Exchange::Net::PeerClosed> {
  template <typename ParseContext>
  constexpr auto parse(ParseContext& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for PeerClosed");
    return it;
  }

  template <typename FormatContext>
  auto format(const Exchange::Net::PeerClosed&, FormatContext& ctx) const {
    return std::format_to(ctx.out(), "PeerClosed");
  }
};

template <>
struct std::formatter<Exchange::Net::CloseReason> {
  template <typename ParseContext>
  constexpr auto parse(ParseContext& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for CloseReason");
    return it;
  }

  template <typename FormatContext>
  auto format(const Exchange::Net::CloseReason& reason,
              FormatContext& ctx) const {
    return std::visit(
        [&ctx]<typename R>(const R& r) {
          if constexpr (std::is_same_v<R, Exchange::Net::PeerClosed>)
            return std::format_to(ctx.out(), "peer closed");
          else if constexpr (std::is_same_v<R,
                                            Exchange::Net::Wire::DecodeError>)
            return std::format_to(ctx.out(), "decode error: {}", r);
          else
            return std::format_to(ctx.out(), "net error: {}", r);
        },
        reason);
  }
};
