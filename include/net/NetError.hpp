#pragma once

#include <format>
#include <system_error>

#include "utility/EnumToString.hpp"
namespace Exchange::Net {
enum class NetOp {
  Socket,       // create new Socket
  SetSockOpt,   // change Socket setting
  Bind,         // attach Socket to address and port
  Listen,       // make Socket listen, queues incoming connections
  Accept,       // accepts next queued connection
  Connect,      // opens a connection to a server
  Recv,         // read bytes that arrived
  Send,         // send bytes to kernel for transimission
  GetSockName,  // reports which address and port to which a socket binds
  GetPeerName,  // reports which address and port to which a peer binds
};

struct NetError {
  NetOp op;
  int err;

  friend bool operator==(const NetError& a, const NetError& b) = default;
};

}  // namespace Exchange::Net

template <>
struct std::formatter<Exchange::Net::NetError> {
  constexpr auto parse(std::format_parse_context& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("Invalid format specifier for NetError");
    return it;
  }

  auto format(const Exchange::Net::NetError& e,
              std::format_context& ctx) const {
    return std::format_to(ctx.out(), "op: {}, err: {}", enum_to_string(e.op),
                          std::system_category().message(e.err));
  }
};
