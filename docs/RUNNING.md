# Running

What each binary is, how to start it, and the checks that stand in for a unit
test suite. Build first — see [BUILDING.md](BUILDING.md).

- [The engine smoke test](#the-engine-smoke-test)
- [Verification](#verification)

## The engine smoke test

`app` is a hand-rolled smoke test of the engine (`src/main.cpp`). There is no
unit-test suite and none should be added — correctness lives here, in the
benchmarks, and in the flash1 conformance harness.

```bash
./build/debug/app       # sanitized — the one you want while developing
./build/release/app     # also valid; it checks with a local check() helper,
                        # not assert(), so NDEBUG does not compile it away
```

It prints each failure and exits non-zero, so it works as a CI step.

## Verification

There is no unit-test suite. The substitute is `app` under the `debug` tree,
plus the flash1 conformance harness, which is the real gate for engine
correctness — see [BENCHMARKING.md](BENCHMARKING.md#the-flash1-harness).
