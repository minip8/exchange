# One test file per unit under include/net/, plus ConnectionTest.cpp for
# behaviour that needs several sockets cooperating.
add_executable(net_tests
  SocketTest.cpp
  EndpointTest.cpp
  NetErrorTest.cpp
  ProtocolTest.cpp
  ValidateTest.cpp
  SessionTest.cpp
  ServerTest.cpp
  ConnectionTest.cpp
)
# `net` brings in include/ and debug_options (sanitizers + warnings in Debug).
target_link_libraries(net_tests PRIVATE net GTest::gtest_main)

# Registers every TEST as its own ctest entry, so ctest runs each one in a
# fresh process (a clean fd table per test). PRE_TEST lists the tests when
# ctest runs rather than as a post-build step, so a build never has to
# execute a sanitized binary. TIMEOUT turns a hung test (a recv loop that
# never sees EOF, a blocking call with no peer) into a failure in seconds
# rather than ctest's default 1500.
gtest_discover_tests(net_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 10)
