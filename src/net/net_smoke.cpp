// net_smoke: does the networking layer work at all? One happy path, end to
// end — listen on loopback, connect, accept, and check both ends agree on who
// is who. Exits non-zero at the first failure, so it works as a CI step.
//
// Detailed behaviour (error paths, ownership, byte order) is tested in
// tests/net/ with GoogleTest: `ctest --preset debug`.

#include <sys/socket.h>

#include <cstdlib>
#include <expected>
#include <format>
#include <print>
#include <string_view>
#include <type_traits>
#include <utility>

#include "net/Endpoint.hpp"
#include "net/NetError.hpp"
#include "net/Socket.hpp"

namespace {
using namespace Exchange::Net;

[[noreturn]] void fail(std::string_view step, std::string_view why) {
  std::println(stderr, "net_smoke: FAIL at '{}': {}", step, why);
  std::exit(EXIT_FAILURE);
}

// Unwraps `r`, or reports which step failed and exits. Not assert: Release
// defines NDEBUG, and the checks must run in every config.
template <typename T>
T orDie(std::expected<T, NetError> r, std::string_view step) {
  if (!r) fail(step, std::format("{}", r.error()));
  if constexpr (!std::is_void_v<T>) return std::move(*r);
}
}  // namespace

int main() {
  Socket listener = orDie(Socket::open(AF_INET, SOCK_STREAM), "open listener");
  orDie(listener.setsockopt(SOL_SOCKET, SO_REUSEADDR, 1), "set SO_REUSEADDR");
  orDie(listener.bind(Endpoint::loopback(Port{0})), "bind to loopback");
  orDie(listener.listen(), "listen");
  const Endpoint server = orDie(listener.localEndpoint(), "listener endpoint");

  Socket client = orDie(Socket::open(AF_INET, SOCK_STREAM), "open client");
  orDie(client.connect(server), "connect");
  auto [conn, peer] = orDie(listener.accept(), "accept");

  const Endpoint clientLocal = orDie(client.localEndpoint(), "client endpoint");
  const Endpoint connPeer = orDie(conn.peerEndpoint(), "server-side peer");
  if (peer != clientLocal || connPeer != clientLocal) {
    fail("compare endpoints", "the two ends disagree about the client");
  }

  // TODO: once Socket has send/recv, push one byte across and check it lands.

  std::println("net_smoke: OK (client port {} -> server port {})",
               clientLocal.port.value, server.port.value);
  return EXIT_SUCCESS;
}
