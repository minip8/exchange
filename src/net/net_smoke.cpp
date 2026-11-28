#include <fcntl.h>
#include <unistd.h>

#include <print>
#include <string_view>
#include <utility>

#include "net/Socket.hpp"

namespace {
int g_failures{0};

// Not `assert`: Release defines NDEBUG, and the checks must run in every
// config.
void check(bool condition, std::string_view what) {
  if (!condition) {
    std::println("FAIL: {}", what);
    ++g_failures;
  }
}

// Asks the kernel rather than the object: F_GETFD fails with EBADF iff `fd`
// is not an open descriptor in this process. Fd numbers are reused (the
// lowest free one is handed out next), so call this immediately after the
// event under test, before anything else can open a file.
bool isOpen(int fd) { return ::fcntl(fd, F_GETFD) != -1; }

// A fresh descriptor to own. dup(0) is cheap and needs no networking.
int freshFd() { return ::dup(0); }

void testSocketMoves() {
  using Exchange::Net::Socket;

  // 1. Construction takes ownership of a live fd.
  {
    const Socket s{freshFd()};
    check(s.fd() >= 0, "constructed socket holds an fd");
    check(isOpen(s.fd()), "constructed socket's fd is open");
  }

  // 2. The destructor closes.
  {
    int n{-1};
    {
      const Socket s{freshFd()};
      n = s.fd();
    }
    check(!isOpen(n), "destructor closes the fd");
  }

  // 3. Move construction transfers ownership and empties the source.
  {
    Socket a{freshFd()};
    const int n{a.fd()};
    const Socket b{std::move(a)};
    check(a.fd() == -1, "move ctor empties the source");
    check(b.fd() == n, "move ctor transfers the fd number");
    check(isOpen(n), "move ctor leaves the fd open");
  }

  // 4. A moved-from socket's destructor must not close what it gave away.
  {
    int n{-1};
    {
      Socket outer{freshFd()};
      n = outer.fd();
      {
        Socket inner{std::move(outer)};
        outer = std::move(inner);  // hand it back; `inner` dies empty
      }
      check(isOpen(n), "moved-from destructor does not close");
    }
    check(!isOpen(n), "final owner's destructor closes");
  }

  // 5. Move assignment closes the target's old fd, then takes the source's.
  {
    Socket a{freshFd()};
    Socket b{freshFd()};
    const int old_a{a.fd()};
    const int old_b{b.fd()};
    a = std::move(b);
    check(!isOpen(old_a), "move assign closes the target's old fd");
    check(a.fd() == old_b, "move assign takes the source's fd");
    check(isOpen(old_b), "move assign leaves the taken fd open");
    check(b.fd() == -1, "move assign empties the source");
  }

  // 6. Self-move is a no-op. Through a reference so -Wself-move can't see it,
  // which is also how self-moves arise in real code: two names, one object.
  {
    Socket a{freshFd()};
    const int n{a.fd()};
    Socket& alias{a};
    a = std::move(alias);
    check(a.fd() == n, "self-move keeps the fd number");
    check(isOpen(n), "self-move keeps the fd open");
  }

  // 7. Move-assigning into an empty socket closes nothing.
  {
    Socket a{freshFd()};
    Socket b{std::move(a)};  // a is now empty
    const int n{b.fd()};
    a = std::move(b);
    check(a.fd() == n, "move assign into empty takes the fd");
    check(isOpen(n), "move assign into empty leaves it open");
  }
}
}  // namespace

int main() {
  testSocketMoves();

  if (g_failures == 0) {
    std::println("net_smoke: all checks passed");
    return 0;
  }
  std::println("net_smoke: {} check(s) failed", g_failures);
  return 1;
}
