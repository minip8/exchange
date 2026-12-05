#pragma once

#include <cstdint>
#include <format>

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

template <>
struct std::formatter<Exchange::Net::Ipv4> {
  constexpr auto parse(std::format_parse_context& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for Ipv4");
    return it;
  }

  auto format(const Exchange::Net::Ipv4& ip, std::format_context& ctx) const {
    uint32_t mask = 0xFF000000;
    return std::format_to(ctx.out(), "{}.{}.{}.{}", (mask & ip.value) >> 24,
                          ((mask >> 8) & ip.value) >> 16,
                          ((mask >> 16) & ip.value) >> 8,
                          (mask >> 24) & ip.value);
  }
};

template <>
struct std::formatter<Exchange::Net::Port> : std::formatter<uint16_t> {
  auto format(const Exchange::Net::Port& p, std::format_context& ctx) const {
    return std::formatter<uint16_t>::format(p.value, ctx);
  }
};

template <>
struct std::formatter<Exchange::Net::Endpoint> {
  constexpr auto parse(std::format_parse_context& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for Endpoint");
    return it;
  }

  auto format(const Exchange::Net::Endpoint& e,
              std::format_context& ctx) const {
    return std::format_to(ctx.out(), "{}:{}", e.ip, e.port);
  }
};
