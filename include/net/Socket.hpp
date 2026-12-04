#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <utility>

#include "net/Endpoint.hpp"
#include "net/NetError.hpp"

namespace Exchange::Net {
class Socket {
 public:
  explicit Socket(int fd) noexcept : m_fd{fd} {}

  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  Socket(Socket&& o) noexcept : m_fd{std::exchange(o.m_fd, -1)} {}
  Socket& operator=(Socket&& o) noexcept;

  ~Socket();

  [[nodiscard]] static std::expected<Socket, NetError> open(int domain,
                                                            int type,
                                                            int protocol = 0);

  [[nodiscard]] int fd() const noexcept { return m_fd; }
  [[nodiscard]] bool valid() const noexcept { return fd() >= 0; }

  [[nodiscard]] std::expected<void, NetError> setsockopt(int level, int name,
                                                         int value);
  [[nodiscard]] std::expected<void, NetError> bind(Endpoint local);
  [[nodiscard]] std::expected<void, NetError> listen(int backlog);
  [[nodiscard]] std::expected<void, NetError> listen();
  [[nodiscard]] std::expected<std::pair<Socket, Endpoint>, NetError> accept()
      const;
  [[nodiscard]] std::expected<void, NetError> connect(Endpoint remote);
  [[nodiscard]] std::expected<std::size_t, NetError> send(
      std::span<const std::byte> data);
  [[nodiscard]] std::expected<std::size_t, NetError> recv(
      std::span<std::byte> buffer);

  [[nodiscard]] std::expected<Endpoint, NetError> localEndpoint() const;
  [[nodiscard]] std::expected<Endpoint, NetError> peerEndpoint() const;

 private:
  int m_fd{-1};
};

/*
 * opens ipv4 socket with SO_REUSEADDR and binds to endpoint
 */
[[nodiscard]] std::expected<Socket, NetError> listenTcp(Endpoint endpoint);

[[nodiscard]] std::expected<void, NetError> sendAll(
    Socket& s, std::span<const std::byte> data);

/*
 * returns number of bytes received
 */
[[nodiscard]] std::expected<std::size_t, NetError> recvExact(
    Socket& s, std::span<std::byte> buffer);
}  // namespace Exchange::Net
