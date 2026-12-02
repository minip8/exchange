#include "net/Socket.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cassert>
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
  sockaddr_in si{};
  si.sin_family = AF_INET;
  si.sin_port = htons(local.port.value);
  si.sin_addr.s_addr = htonl(local.ip.value);

  return sysResult(::bind(m_fd, reinterpret_cast<sockaddr*>(&si), sizeof(si)),
                   NetOp::Bind)
      .transform(discardResult);
}
std::expected<void, NetError> Socket::listen(int backlog) {
  return sysResult(::listen(m_fd, backlog), NetOp::Listen)
      .transform(discardResult);
}
std::expected<void, NetError> Socket::listen() { return listen(SOMAXCONN); }
std::expected<Endpoint, NetError> Socket::localEndpoint() const {
  sockaddr_in si{};
  socklen_t len{sizeof(si)};
  return sysResult(::getsockname(m_fd, reinterpret_cast<sockaddr*>(&si), &len),
                   NetOp::GetSockName)
      .transform([&si](int) {
        assert(si.sin_family == AF_INET);
        return Endpoint{.ip = {ntohl(si.sin_addr.s_addr)},
                        .port = {ntohs(si.sin_port)}};
      });
}
}  // namespace Exchange::Net
