#pragma once

#include <cstdint>

namespace Exchange::Net {

struct Ipv4 {
  uint32_t value;

  friend bool operator==(Ipv4 a, Ipv4 b) = default;
};

struct Port {
  uint16_t value;

  friend bool operator==(Port a, Port b) = default;
};

/*
 * In host order
 */
struct Endpoint {
  static constexpr Ipv4 kLoopback{0x7F000001};  // 127.0.0.1
  static constexpr Ipv4 kAny{0};                // 0.0.0.0

  Ipv4 ip{};
  Port port{};

  static constexpr Endpoint loopback(Port port) {
    return {.ip = kLoopback, .port = port};
  }

  friend bool operator==(Endpoint a, Endpoint b) = default;
};
}  // namespace Exchange::Net
