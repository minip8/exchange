#include "net/Socket.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <concepts>
#include <expected>
#include <memory>
#include <utility>

#include "net/Endpoint.hpp"
#include "net/NetError.hpp"

namespace {
using namespace Exchange::Net;
/*
 * sys call into an expected
 * pass the result directly in for errno to be accurate
 */
template <std::signed_integral R>
std::expected<R, NetError> sysResult(R rc, NetOp op) {
  if (rc == -1) return std::unexpected(NetError{.op = op, .err = errno});
  return rc;
}

constexpr auto discardResult = [](auto) {};

sockaddr_in toSockaddrIn(const Endpoint e) {
  sockaddr_in si{};
  si.sin_addr.s_addr = htonl(e.ip.value);
  si.sin_port = htons(e.port.value);
  si.sin_family = AF_INET;
  return si;
}

Endpoint toEndpoint(const sockaddr_in si) {
  return {.ip = {ntohl(si.sin_addr.s_addr)}, .port = {ntohs(si.sin_port)}};
}

std::expected<Endpoint, NetError> queryEndpoint(decltype(&::getsockname) query,
                                                int fd, NetOp op) {
  sockaddr_in si{};
  socklen_t len{sizeof(si)};
  return sysResult(query(fd, reinterpret_cast<sockaddr*>(&si), &len), op)
      .and_then([&si, op](int) -> std::expected<Endpoint, NetError> {
        if (si.sin_family != AF_INET)
          return std::unexpected(NetError{.op = op, .err = EAFNOSUPPORT});
        return toEndpoint(si);
      });
}
}  // namespace

namespace Exchange::Net {
Socket& Socket::operator=(Socket&& o) noexcept {
  if (this == std::addressof(o)) return *this;
  if (m_fd >= 0) ::close(m_fd);
  m_fd = std::exchange(o.m_fd, -1);
  return *this;
}

Socket::~Socket() {
  if (m_fd >= 0) ::close(m_fd);
}

std::expected<Socket, NetError> Socket::open(int domain, int type,
                                             int protocol) {
  return sysResult(::socket(domain, type | SOCK_CLOEXEC, protocol),
                   NetOp::Socket)
      .transform([](int fd) { return Socket{fd}; });
}
std::expected<void, NetError> Socket::setsockopt(int level, int name,
                                                 int value) {
  return sysResult(::setsockopt(m_fd, level, name, &value, sizeof(value)),
                   NetOp::SetSockOpt)
      .transform(discardResult);
}
std::expected<void, NetError> Socket::bind(Endpoint local) {
  sockaddr_in si = toSockaddrIn(local);

  return sysResult(::bind(m_fd, reinterpret_cast<sockaddr*>(&si), sizeof(si)),
                   NetOp::Bind)
      .transform(discardResult);
}
std::expected<void, NetError> Socket::listen(int backlog) {
  return sysResult(::listen(m_fd, backlog), NetOp::Listen)
      .transform(discardResult);
}
std::expected<void, NetError> Socket::listen() { return listen(SOMAXCONN); }
std::expected<std::pair<Socket, Endpoint>, NetError> Socket::accept() const {
  sockaddr_in si{};
  socklen_t len{sizeof(si)};
  return sysResult(::accept4(m_fd, reinterpret_cast<sockaddr*>(&si), &len,
                             SOCK_CLOEXEC),
                   NetOp::Accept)
      .transform(
          [&si](int fd) { return std::make_pair(Socket{fd}, toEndpoint(si)); });
}
std::expected<void, NetError> Socket::connect(Endpoint remote) {
  sockaddr_in si = toSockaddrIn(remote);
  return sysResult(
             ::connect(m_fd, reinterpret_cast<sockaddr*>(&si), sizeof(si)),
             NetOp::Connect)
      .transform(discardResult);
}
std::expected<Endpoint, NetError> Socket::localEndpoint() const {
  return queryEndpoint(::getsockname, m_fd, NetOp::GetSockName);
}
std::expected<Endpoint, NetError> Socket::peerEndpoint() const {
  return queryEndpoint(::getpeername, m_fd, NetOp::GetPeerName);
}
std::expected<std::size_t, NetError> Socket::send(
    std::span<const std::byte> data) {
  return sysResult(::send(m_fd, data.data(), data.size_bytes(), MSG_NOSIGNAL),
                   NetOp::Send)
      .transform([](ssize_t n) {  // cannot be negative, since -1 case will
                                  // result in a std::unexpected
        return static_cast<std::size_t>(n);
      });
}
/*
 * assumes non-empty buffer
 */
std::expected<std::size_t, NetError> Socket::recv(std::span<std::byte> buffer) {
  return sysResult(::recv(m_fd, buffer.data(), buffer.size_bytes(), 0),
                   NetOp::Recv)
      .transform([](ssize_t n) {  // cannot be negative, since -1 case will
                                  // result in a std::unexpected
        return static_cast<std::size_t>(n);
      });
}
std::expected<Socket, NetError> listenTcp(Endpoint e) {
  return Socket::open(AF_INET, SOCK_STREAM).and_then([&](Socket&& s) {
    return s.setsockopt(SOL_SOCKET, SO_REUSEADDR, 1)
        .and_then([&] { return s.bind(e); })
        .and_then([&] { return s.listen(); })
        .transform([&] { return std::move(s); });
  });
}
std::expected<void, NetError> sendAll(Socket& s,
                                      std::span<const std::byte> data) {
  std::size_t pos = 0;
  while (pos < data.size()) {
    auto toSend = data.subspan(pos);
    auto res = s.send(toSend);
    if (!res.has_value()) {
      if (res.error().err == EINTR) continue;
      return std::unexpected(res.error());
    }
    pos += res.value();
  }
  return {};
}
std::expected<std::size_t, NetError> recvExact(Socket& s,
                                               std::span<std::byte> buffer) {
  std::size_t pos = 0;
  while (pos < buffer.size()) {
    auto rest = buffer.subspan(pos);
    auto res = s.recv(rest);
    if (!res.has_value()) {
      if (res.error().err == EINTR) continue;
      return std::unexpected(res.error());
    }
    if (res.value() == 0) return pos;
    pos += res.value();
  }
  return pos;
}
}  // namespace Exchange::Net
