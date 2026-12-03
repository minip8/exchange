// Endpoint.hpp: the host-order value types.

#include <gtest/gtest.h>

#include "NetTestSupport.hpp"
#include "net/Endpoint.hpp"

namespace {
using namespace Exchange::Net;

// Host order: the most significant byte is the first octet.
TEST(EndpointTest, WellKnownAddressesAreInHostOrder) {
  EXPECT_EQ(Endpoint::kLoopback.value, 0x7F000001u);  // 127.0.0.1
  EXPECT_EQ(Endpoint::kAny.value, 0u);                // 0.0.0.0
}

TEST(EndpointTest, LoopbackFactorySetsAddressAndPort) {
  constexpr Endpoint e{Endpoint::loopback(Port{8080})};
  EXPECT_EQ(e.ip, Endpoint::kLoopback);
  EXPECT_EQ(e.port, Port{8080});
}

TEST(EndpointTest, DefaultIsAnyAddressPortZero) {
  const Endpoint e{};
  EXPECT_EQ(e.ip, Endpoint::kAny);
  EXPECT_EQ(e.port, Port{0});
}

TEST(EndpointTest, EqualityComparesAddressAndPort) {
  const Endpoint a{Endpoint::loopback(Port{1})};
  EXPECT_EQ(a, Endpoint::loopback(Port{1}));
  EXPECT_NE(a, Endpoint::loopback(Port{2}));
  EXPECT_NE(a, (Endpoint{.ip = Endpoint::kAny, .port = Port{1}}));
}

}  // namespace
