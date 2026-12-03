// NetError.hpp: the std::formatter specialisation.

#include <gtest/gtest.h>

#include <cerrno>
#include <format>
#include <string>
#include <system_error>

#include "net/NetError.hpp"

namespace {
using namespace Exchange::Net;

// Compared against system_category() rather than a literal, so the test does
// not depend on the C library's wording or locale.
TEST(NetErrorTest, FormatsOpNameAndErrnoMessage) {
  const NetError e{.op = NetOp::Bind, .err = EADDRINUSE};
  EXPECT_EQ(std::format("{}", e),
            "op: Bind, err: " + std::system_category().message(EADDRINUSE));
}

TEST(NetErrorTest, OutOfRangeOpFormatsAsUnknown) {
  const NetError e{.op = static_cast<NetOp>(999), .err = EBADF};
  EXPECT_EQ(std::format("{}", e),
            "op: <unknown>, err: " + std::system_category().message(EBADF));
}

// std::format checks format strings at compile time, so a bad specifier there
// would not even build. vformat takes the string at run time, which is the
// only way to reach the throw in parse().
TEST(NetErrorTest, RejectsFormatSpecifiers) {
  const NetError e{.op = NetOp::Bind, .err = EADDRINUSE};
  const std::string spec{"{:x}"};
  EXPECT_THROW((void)std::vformat(spec, std::make_format_args(e)),
               std::format_error);
}

}  // namespace
