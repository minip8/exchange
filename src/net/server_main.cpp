#include <sys/socket.h>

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
  while (true) {
    auto accepted = listener.accept();
    if (!accepted.has_value()) {
      std::println(stderr, "err: {}", accepted.error());
      continue;
    }
    auto& [conn, peer] = *accepted;
    std::array<std::byte, 4096> buf{};
    while (true) {
      auto n = conn.recv(buf);
      if (!n.has_value()) {
        std::println(stderr, "err: {}", n.error());
        break;
      }
      if (*n == 0) break;
      if (auto res = sendAll(conn, std::span{buf}.first(*n)); !res) {
        std::println(stderr, "err: {}", res.error());
        break;
      }
    }
  }
}
