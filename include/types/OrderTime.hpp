#pragma once

#include <chrono>

namespace Exchange::Types {
struct OrderTime {
  using T = std::chrono::time_point<std::chrono::steady_clock>;
  T value{};

  explicit OrderTime(T v) : value(v) {}

  auto operator<=>(const OrderTime&) const = default;
};
}  // namespace Exchange::Types
