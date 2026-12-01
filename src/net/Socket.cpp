#include "net/Socket.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <expected>
#include <memory>
#include <utility>

#include "net/NetError.hpp"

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
  const int s = ::socket(domain, type | SOCK_CLOEXEC, protocol);
  if (s == -1) return std::unexpected(NetError{NetOp::Socket, errno});
  return Socket{s};
}
}  // namespace Exchange::Net
