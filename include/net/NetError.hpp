#pragma once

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
};

struct NetError {
  NetOp op;
  int err;
};
}  // namespace Exchange::Net
