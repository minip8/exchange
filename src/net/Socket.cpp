#include "net/Socket.hpp"

#include <unistd.h>

#include <memory>
#include <utility>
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
}  // namespace Exchange::Net
