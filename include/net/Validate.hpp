#pragma once

#include <expected>

#include "net/Protocol.hpp"
#include "types/OrderPrice.hpp"
#include "types/OrderQuantity.hpp"
#include "types/OrderSide.hpp"
#include "types/Symbol.hpp"

namespace Exchange::Net {
using namespace Exchange::Types;
struct ValidNewOrder {
  std::uint64_t clientOrderId;
  Symbol symbol;
  OrderSide side;
  OrderPrice price;
  OrderQuantity quantity;
};

[[nodiscard]] std::expected<ValidNewOrder, Wire::RejectReason> validate(
    const Wire::NewOrder& order);
}  // namespace Exchange::Net
