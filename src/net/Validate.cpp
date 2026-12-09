#include "net/Validate.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <string_view>

#include "net/Protocol.hpp"
#include "types/OrderPrice.hpp"
#include "types/OrderQuantity.hpp"
#include "types/OrderSide.hpp"

namespace Exchange::Net {
std::expected<ValidNewOrder, Wire::RejectReason> validate(
    const Wire::NewOrder& order) {
  std::size_t nullTermIdx = static_cast<std::size_t>(std::ranges::distance(
      order.symbol.begin(),
      std::ranges::find_if(order.symbol, [](char c) { return c == '\0'; })));
  if (nullTermIdx == 0 ||
      !std::ranges::all_of(order.symbol.begin() + nullTermIdx,
                           order.symbol.end(),
                           [](char c) { return c == '\0'; }))
    return std::unexpected(Wire::RejectReason::InvalidSymbol);

  Symbol symbol{std::string_view{order.symbol.data(), nullTermIdx}};

  auto side = [&order] -> std::optional<OrderSide> {
    switch (order.side) {
      case static_cast<std::uint8_t>(Wire::kSideBuy):
        return OrderSide::Buy;
      case static_cast<std::uint8_t>(Wire::kSideSell):
        return OrderSide::Sell;
      default:
        return std::nullopt;
    }
  }();

  if (!side.has_value())
    return std::unexpected(Wire::RejectReason::InvalidSide);

  if (order.quantity == 0)
    return std::unexpected(Wire::RejectReason::InvalidQuantity);
  if (order.price == 0)
    return std::unexpected(Wire::RejectReason::InvalidPrice);

  return ValidNewOrder{.clientOrderId = order.clientOrderId,
                       .symbol = symbol,
                       .side = *side,
                       .price = OrderPrice{order.price},
                       .quantity = OrderQuantity{order.quantity}};
}
}  // namespace Exchange::Net
