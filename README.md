# cpp-exchange

https://minip8.github.io/#project/cpp-exchange

Hand written code + Claude's help to test and benchmark it :)

```bash
cmake --preset debug && cmake --build --preset debug     # develop here
cmake --preset release && cmake --build --preset release # benchmark here
```

## Docs

- **[docs/BUILDING.md](docs/BUILDING.md)** — prerequisites, the three build
  trees (`debug` / `tsan` / `release`), every preset, and where binaries land.
- **[docs/RUNNING.md](docs/RUNNING.md)** — the smoke test and the checks that
  stand in for an engine unit-test suite.
- **[docs/BENCHMARKING.md](docs/BENCHMARKING.md)** — Google Benchmark, the
  flash1 conformance harness, and how to read the numbers.
- **[docs/bench/](docs/bench/README.md)** — benchmark results, commit by
  commit, with plots.
- **[docs/PROTOCOL.md](docs/PROTOCOL.md)** — the wire protocol.

## Benchmarks at a glance

[flash1](https://github.com/flash1-dev/matching-engine-benchmark) throughput in
M msgs/s. The score is the **worst-case scenario**, not the average. All six
commits were re-measured in one sitting with the same benchmark sources; the
full write-up and plots are in **[docs/bench/](docs/bench/README.md)**.

| Commit | Change | Worst case | flash-crash |
|---|---|---|---|
| [`612785f`](docs/bench/README.md#612785f) | all `Order`s in one `std::vector` | **0.06** (flash-crash) | 0.06 |
| [`28895d3`](docs/bench/README.md#28895d3) | sorted `PriceLevel`s, empty levels erased | **1.02** (static) | 3.55 |
| [`83bd5ae`](docs/bench/README.md#83bd5ae) | `match` templated on `OrderSide` | **1.11** (static) | 3.64 |
| [`f8c5fb6`](docs/bench/README.md#f8c5fb6) | per-book `Symbol`, `if constexpr` side | **1.12** (static) | 3.74 |
| [`586ecc6`](docs/bench/README.md#586ecc6) | levels stored best-price-last | **1.21** (static) | 11.53 |
| [`cb5c9ca`](docs/bench/README.md#cb5c9ca) | orders stored newest-first (reverted) | **0.58** (static) | 10.88 |
