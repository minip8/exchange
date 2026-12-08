#include "net/Protocol.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace Exchange::Net::Wire {

std::size_t encode(const NewOrder& order, std::span<std::byte> buffer) {
  assert(std::ranges::all_of(order.reserved, [](auto x) { return x == 0; }));
  auto frame = buffer.first<frameSize<NewOrder>>();
  auto headerSpan = frame.first<sizeof(Header)>();
  auto orderSpan = frame.subspan<sizeof(Header)>();
  Header header{.length = frameSize<NewOrder>,
                .type = NewOrder::kType,
                .version = kVersion};
  std::memcpy(headerSpan.data(), &header, sizeof(header));
  std::memcpy(orderSpan.data(), &order, sizeof(order));
  return frameSize<NewOrder>;
}

}  // namespace Exchange::Net::Wire
