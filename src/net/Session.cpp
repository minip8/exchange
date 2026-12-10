#include "net/Session.hpp"

#include <cassert>
#include <chrono>
#include <utility>

#include "engine/Order.hpp"
#include "net/Protocol.hpp"
#include "net/Validate.hpp"
#include "types/EngineError.hpp"
#include "types/OrderId.hpp"
#include "types/OrderTime.hpp"

namespace Exchange::Net {
namespace {
Wire::RejectReason toRejectReason(Types::EngineError e) {
  using enum Types::EngineError;
  switch (e) {
    case SymbolNotFound:
    case OrderBookNotFound:
      return Wire::RejectReason::UnknownSymbol;
    case OrderNotFound:
      return Wire::RejectReason::OrderNotFound;

    case Success:
    case DuplicateSymbol:
    case SymbolTooLong:
      assert(false && "engine error that order entry cannot produce");
      return Wire::RejectReason::UnknownSymbol;
  }
  std::unreachable();
}
}  // namespace

Wire::ServerMessage Session::handle(const Wire::NewOrder& newOrder) {
  auto validNewOrder = validate(newOrder);
  if (!validNewOrder.has_value())
    return Wire::Reject{
        .clientOrderId = newOrder.clientOrderId,
        .reason = static_cast<std::uint8_t>(validNewOrder.error())};

  auto bookId = m_engine.get().resolve(validNewOrder->symbol);
  if (!bookId.has_value())
    return Wire::Reject{
        .clientOrderId = newOrder.clientOrderId,
        .reason = static_cast<std::uint8_t>(toRejectReason(bookId.error()))};

  Engine::Order order(validNewOrder->price,
                      Engine::OrderTime{std::chrono::steady_clock::now()},
                      validNewOrder->quantity, validNewOrder->side);

  Engine::OrderId orderId = order.id;
  auto addResult = m_engine.get().addOrder(*bookId, std::move(order));
  if (!addResult.has_value())
    return Wire::Reject{
        .clientOrderId = newOrder.clientOrderId,
        .reason = static_cast<std::uint8_t>(toRejectReason(addResult.error()))};

  return Wire::Ack{.clientOrderId = validNewOrder->clientOrderId,
                   .orderId = orderId.value};
}
}  // namespace Exchange::Net
