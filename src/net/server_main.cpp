#include <sys/socket.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <print>
#include <span>

#include "net/Endpoint.hpp"
#include "net/Socket.hpp"
int main() {
  using namespace Exchange::Net;
  auto opened = listenTcp(Endpoint::loopback({9000}));
  if (!opened) {
    std::println(stderr, "err: {}", opened.error());
    return 1;
  }
  auto& listener = *opened;
  constexpr std::string_view prefix = "hello ";
  std::array<std::byte, 4096> recvBuf;
  std::array<std::byte, recvBuf.size() + prefix.size()> sendBuf;
  // copy string into sendBuf prefix
  {
    static_assert(prefix.size() <= sendBuf.size());
    auto prefixBytes = std::as_bytes(std::span{prefix});
    std::ranges::copy(prefixBytes, sendBuf.begin());
  }
  while (true) {
    auto accepted = listener.accept();
    if (!accepted.has_value()) {
      std::println(stderr, "err: {}", accepted.error());
      continue;
    }
    auto& [conn, peer] = *accepted;
    std::println("connected: {}", peer);
    while (true) {
      auto n = conn.recv(recvBuf);
      if (!n.has_value()) {
        std::println(stderr, "err: {}", n.error());
        break;
      }
      if (*n == 0) break;
      std::copy(recvBuf.begin(), recvBuf.begin() + *n,
                sendBuf.begin() + prefix.size());
      if (auto res =
              sendAll(conn, std::span{sendBuf}.first(prefix.size() + *n));
          !res) {
        std::println(stderr, "err: {}", res.error());
        break;
      }
    }
    std::println("disconnected: {}", peer);
  }
}
