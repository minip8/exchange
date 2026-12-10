# Networking layer: everything except the two mains.
add_library(net
  Socket.cpp
  Protocol.cpp
  Validate.cpp
  Session.cpp
  Server.cpp
)
# PUBLIC: net's headers will name engine types, so anything that uses net
# needs engine too. This also brings in include/ and debug_options.
target_link_libraries(net PUBLIC engine)

add_executable(exchange_server server_main.cpp)
target_link_libraries(exchange_server PRIVATE net)

add_executable(net_smoke net_smoke.cpp)
target_link_libraries(net_smoke PRIVATE net)
