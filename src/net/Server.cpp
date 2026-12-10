#include "net/Server.hpp"

#include <array>
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <expected>
#include <span>
#include <variant>

#include "net/NetError.hpp"
#include "net/Protocol.hpp"
#include "net/Session.hpp"

namespace Exchange::Net {

namespace {
Wire::ServerMessage dispatch(const Wire::ClientMessage& clientMsg,
                             Session& session) {
  return std::visit(
      [&session](const auto& msg) -> Wire::ServerMessage {
        return session.handle(msg);
      },
      clientMsg);
}

std::expected<void, NetError> sendMessage(
    Socket& socket, const Wire::ServerMessage& serverMsg) {
  std::array<std::byte, kMaxFrameSize<Wire::ServerMessage>> frame;
  const std::size_t n =
      std::visit([&frame](const auto& msg) { return Wire::encode(msg, frame); },
                 serverMsg);
  return sendAll(socket, std::span{frame}.first(n));
}
}  // namespace

CloseReason serveConnection(Socket conn, Session& session) {
  std::array<std::byte, kRecvBufferSize> recvBuffer{};
  std::size_t held = 0;

  while (true) {
    assert(held < kRecvBufferSize);

    auto n = conn.recv(std::span{recvBuffer}.subspan(held));
    if (!n.has_value()) {
      if (n.error().err == EINTR) continue;
      return n.error();
    }
    if (*n == 0) return PeerClosed{};
    held += *n;

    std::size_t pos = 0;
    while (true) {
      auto res = Wire::decodeClientMessage(
          std::span{recvBuffer}.subspan(pos, held - pos));
      if (!res.has_value()) return res.error();
      if (!res->has_value()) break;
      auto reply = dispatch((*res)->message, session);
      if (auto sendRes = sendMessage(conn, reply); !sendRes.has_value())
        return sendRes.error();
      pos += (*res)->consumed;
    }

    std::memmove(recvBuffer.data(), recvBuffer.data() + pos, held - pos);
    held -= pos;
  }
}
}  // namespace Exchange::Net
