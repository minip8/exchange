#pragma once

#include <utility>
namespace Exchange::Net {
class Socket {
 public:
  explicit Socket(int fd) noexcept : m_fd{fd} {}

  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  Socket(Socket&& o) noexcept : m_fd{std::exchange(o.m_fd, -1)} {}
  Socket& operator=(Socket&& o) noexcept;

  ~Socket();

  [[nodiscard]] int fd() const noexcept { return m_fd; }
  [[nodiscard]] bool valid() const noexcept { return fd() >= 0; }

 private:
  int m_fd{-1};
};
}  // namespace Exchange::Net
