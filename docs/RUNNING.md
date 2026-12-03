# Running

What each binary is, how to start it, and the checks that stand in for a unit
test suite. Build first — see [BUILDING.md](BUILDING.md).

- [The engine smoke test](#the-engine-smoke-test)
- [The networking smoke test and tests](#the-networking-smoke-test-and-tests)
- [Verification](#verification)

## The engine smoke test

`app` is a hand-rolled smoke test of the engine (`src/main.cpp`). The engine
has no unit-test suite and none should be added — its correctness lives here,
in the benchmarks, and in the flash1 conformance harness. (That rule is
engine-only: the networking layer has no external harness, so it carries its
own tests — see below.)

```bash
./build/debug/app       # sanitized — the one you want while developing
./build/release/app     # also valid; it checks with a local check() helper,
                        # not assert(), so NDEBUG does not compile it away
```

It prints each failure and exits non-zero, so it works as a CI step.

## The networking smoke test and tests

`net_smoke` (`src/net/net_smoke.cpp`) is a smoke test only: one happy path —
listen on loopback, connect, accept, check both ends agree — exiting non-zero at
the first failure.

```bash
cmake --build --preset smoke
./build/debug/src/net/net_smoke
```

The detailed tests are GoogleTest, in `tests/net/`: one `<Unit>Test.cpp` per
header under `include/net/`, plus `ConnectionTest.cpp` for multi-socket
behaviour. They build into one `net_tests` binary and run through ctest, which
gives each test its own process:

```bash
cmake --build --preset debug              # or: --preset tests (just net_tests)
ctest --preset debug                      # also: tsan, release
ctest --preset debug -R 'SocketTest\.'    # a subset, by regex
./build/debug/tests/net/net_tests --gtest_filter='ConnectionTest.*'
```

## Verification

The engine has no unit-test suite. The substitute is `app` under the `debug` tree,
plus the flash1 conformance harness, which is the real gate for engine
correctness — see [BENCHMARKING.md](BENCHMARKING.md#the-flash1-harness).
