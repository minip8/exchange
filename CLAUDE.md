# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

A limit-order-book matching engine written in **C++26**: single-threaded, in-memory, no persistence. It is the thing the flash1 conformance harness measures.

## Build & Run

The build uses **CMake + Ninja** with **g++-16**, driven entirely through `CMakePresets.json`. C++26 with `-fexperimental-library`-level features (`std::expected`, `std::print`, `std::function_ref`, explicit object parameters / "deducing `this`") and **static reflection** (P2996: `^^`, `[: :]`, `template for`, `<meta>`).

**Reflection** needs GCC 16+ and `-freflection`. The base preset pins `CMAKE_CXX_COMPILER=g++-16` (plain `g++` on this machine is 15, which has no reflection), and the top-level `CMakeLists.txt` probes for it at configure time (`EXCHANGE_HAS_REFLECTION`, fatal if missing), then applies `-freflection` directory-wide via `add_compile_options`, gated on each target's `CXX_STANDARD >= 26` (GCC rejects the flag below C++26, and the C++17 googlebenchmark dep inherits directory options) — so every target of ours gets it, including `flash1_adapter`, which does not link `debug_options`. Two consequences:
- The Debug config uses **`_GLIBCXX_ASSERTIONS`, not `_GLIBCXX_DEBUG`**: libstdc++ debug-mode iterators are not consteval-safe, so `<meta>` does not compile under `_GLIBCXX_DEBUG`, and that macro cannot be scoped per-TU (it changes container layouts → ODR violation). Revisit when libstdc++ fixes it.
- **clangd (clang 21) has no P2996.** `.clangd` strips `-freflection` and defines `__clangd__`; fence reflecting code with `#ifndef __clangd__` (see `include/utility/EnumToString.hpp`).

Changing the compiler of an existing tree needs `cmake --preset <name> --fresh`.

Three **single-config** trees, one per config, each pinned by a preset: `build/debug/` (the development default — ASan/UBSan/LSan + `_GLIBCXX_ASSERTIONS`), `build/tsan/` (ThreadSanitizer, for anything multi-threaded) and `build/release/` (optimized, sanitizer-free, the only config benchmarks may run in). Which sanitizers the Debug config carries is selected by `EXCHANGE_SANITIZER` (`address` | `thread` | `none`). Because the trees are single-config, artifacts land directly in the tree with **no per-config subdirectory**, and `--config` is never used — passing it to a single-config tree is silently ignored, which is exactly the failure this layout exists to prevent. Always address a tree by its preset, never by an ad-hoc `-B` path.

```bash
# Configure (once per tree; re-running is idempotent and cheap)
cmake --preset debug
cmake --preset release

# Build
cmake --build --preset debug      # everything, Debug
cmake --build --preset release    # everything, Release
cmake --build --preset tsan       # everything, ThreadSanitizer
cmake --build --preset bench      # just exchange_bench (Release)
cmake --build --preset flash1     # just the flash1 adapter (Release)

# Run the smoke-test executables
./build/debug/app
./build/debug/src/net/net_smoke

# Run the networking tests (GoogleTest, via ctest)
ctest --preset debug
ctest --preset debug -R 'SocketTest\.'   # a subset, by regex

# Run benchmarks
./build/release/bench/google/exchange_bench

# Run a single benchmark by name (regex)
./build/release/bench/google/exchange_bench --benchmark_filter='BM_AddOrder.*'

# JSON output for regression gating (see bench/google/CMakeLists.txt for the intended CI flow)
./build/release/bench/google/exchange_bench --benchmark_format=json > bench_results.json
```

`cmake --preset` resolves `CMakePresets.json` from the **current working directory**, so scripts that may be invoked from anywhere must `cd` to the repo root first (both `scripts/run_flash1.sh` and `scripts/bench_pipeline.sh` do).

The **engine** has **no unit-test suite** and none should be added — its correctness is exercised via `src/main.cpp`, the benchmarks, and the flash1 conformance harness (the real gate for the engine; see below). The rule is engine-only: the **networking layer** has no external harness to lean on, so it carries its own tests (see "Networking" below). `src/main.cpp` is a hand-rolled smoke test: it checks with a local `check()` helper rather than `assert`, because Release defines `NDEBUG` and would compile the assertions away. It prints each failure and exits non-zero, so it is usable as a CI step.

`bench/CMakeLists.txt` is a pure dispatcher over two peer suites, each owning its own `CMakeLists.txt`: `bench/google/` (the Google Benchmark microbenchmarks — target `exchange_bench`, which also pins the googlebenchmark FetchContent dependency) and `bench/flash1/` (the external conformance harness adapter). Benchmark results and plots land in the gitignored `bench/results/`, one directory per measured commit.

**Always benchmark the Release config.** `exchange_bench` sets `-O3 -march=native` on itself in every config, but it links `engine`, which propagates `debug_options` as a PUBLIC dependency — so a bench binary built in `build/debug/` is still built with ASan/UBSan/LSan and `_GLIBCXX_ASSERTIONS`. Optimized *and* sanitized numbers are meaningless. Keep Debug for development so the sanitizers catch bugs.

**Never put a `PauseTiming()` in a `for (auto _ : state)` body.** `bench/google/BenchSupport.hpp` documents the two fixture patterns that replace it and why. The short version: pause/resume costs ~640 ns, which swamps operations that take tens of ns, and — the subtler half — a fixture declared inside the loop body is *destroyed* after `ResumeTiming()`, so the destructor lands in the timed region. That defect once made `BM_Engine_AddOrder_Routed`, `BM_Engine_RemoveOrder` and `BM_Engine_AddOrderBook` report the same ~1 ms at 8192 books, because all three were measuring `~SeededEngine` rather than the operation named in the benchmark. Use **Pattern A** (self-inverse pair — run the operation and its inverse so the fixture is unchanged, needing no timer manipulation at all) or **Pattern B** (`KeepRunningBatch` with the rebuild done by move-assigning into a `std::optional` inside the paused region, so the previous fixture's teardown is paused too). No clock reads and no RNG draws inside the timed region either — times come from a monotonic counter (`seqTime`) and randomness is pre-generated into a script.

### flash1 benchmark harness

The [flash1-dev/matching-engine-benchmark](https://github.com/flash1-dev/matching-engine-benchmark) harness is integrated as an external conformance + throughput benchmark. The adapter lives in `bench/flash1/adapter.cpp` and wraps `OrderBook` directly (harness-supplied ids pass through via the explicit-id `Order` constructor). The harness itself is cloned pinned into a gitignored `external/`.

```bash
scripts/fetch_harness.sh                 # one-time: clone + build the harness into external/
scripts/run_flash1.sh build              # build adapter.so into build/release/
scripts/run_flash1.sh audit  [scenario]  # correctness + book state audit
scripts/run_flash1.sh perf   [scenario]  # timed run (also verifies the hash)
scripts/run_flash1.sh challenge          # 10 perf + 1 audit per scenario, worst-case result
```

Also available: `conformance` (pre-flight check) and `explain <scenario>`, which dumps the canonical output and localizes the first divergence — the tool to reach for when a hash mismatches.

Scenarios: `static | normal | swing-25 | swing-40 | flash-crash`. Requires `libboost-dev` (installed system-wide); the scripts hardcode no Boost paths.

`run_flash1.sh build` builds `flash1_adapter` via the `release` preset, so the adapter path is deterministic and perf numbers never depend on how some tree happens to be configured. The adapter is additionally sanitizer-free in *any* config: it compiles `OrderBook.cpp` directly rather than linking `engine`, so `debug_options` never reaches it.

### Benchmark pipeline (run + record + plot)

`scripts/bench_pipeline.sh` runs the Google Benchmark suite (Release) plus one flash1 `perf` rep per scenario, writes a timestamped + git-SHA-tagged record JSON to gitignored `bench/results/<shortsha>/`, and renders PNGs. Flags: `--full` (10 flash1 reps/scenario — challenge-style scoring), `--skip-flash1`, `--skip-hist`, `--plot-only`. Plotting needs `uv`; Python deps are declared inline in `scripts/plot_bench.py` (PEP 723). The flash1 baseline used for reference lines is hardcoded in `plot_bench.py` (`BASELINE_MPS`) — keep it in sync with the numbers below.

**Each measured commit owns a directory.** `bench/results/<shortsha>/` holds that commit's record *and* the snapshot plots rendered from it (`flash1.png`, `gb.png`, `flash1_latency.png`), so one commit's data can be analysed on its own; only the cross-commit trend charts (`flash1_history.png`, `gb_history.png`) live at the root in `bench/results/plots/`. A directory counts as a commit's iff its name is exactly seven hex characters — that shape test, not an allow-list, is what keeps `plots/`, `net/` and `archive_broken_suite/` out of the history walk while they sit as siblings. A commit measured more than once keeps every record, and the newest drives its plots. `--plot-only` re-renders every commit's snapshots plus the trend. Plots reach git only via `scripts/publish_bench_plots.sh`, which copies the README's PNGs into tracked `docs/bench/<shortsha>/` and prints the matching markdown through `scripts/bench_summary.py`.

`bench_pipeline.sh` invokes `exchange_bench` **twice**: the default run excludes the flash1 replay benchmarks (`--benchmark_filter='-^BM_Flash1_'` — the leading `-` is Google Benchmark's negative filter), and a second filtered run does only those, writing the per-op latency sidecar. Different processes, so a 2M-message stream replay cannot perturb the microbenchmarks being trended. See "flash1 per-operation latency distribution" below.

Google Benchmark runs at **1 repetition** in both `bench_pipeline.sh` and `bench_backfill.sh`, in every mode — neither script exposes a knob for it. Records therefore carry a single `iteration` row per benchmark and no aggregates; `plot_bench.py` handles that (its `gb_entries` falls back to `iteration` rows, and `gb_stddev` returns `None`, so the trend chart draws no spread band).

Note that one repetition cannot separate a real few-percent change from machine drift, and reading a single-rep cross-run delta as signal is a mistake this repo has already made once — treat small deltas between records as noise unless a repeated manual run confirms them (`exchange_bench --benchmark_repetitions=N` directly).

`scripts/bench_backfill.sh` re-measures *historical* commits with the current bench sources: one git worktree per commit, this tree's `bench/google/` copied in, recorded against the commit's own sha and commit date. `bench_pipeline.sh` cannot do this — it always records HEAD at wall-clock now. Use it after changing a benchmark, because records made by two different versions of a benchmark are not comparable and will otherwise put a fake cliff in the trend chart. Flags: `--flash1-reps N`, `--skip-flash1`, `--skip-hist`, `--hist-only`.

**`--hist-only`** runs only the per-op latency pass and folds it into the record each commit already has, through `plot_bench.py --update-hist` (loads that commit's newest record, fills `flash1_latency`, rewrites at the same path, re-renders). It exists because that measurement is expensive and orthogonal to throughput: merging is safe precisely because the key is additive, so a set of commits measured together keeps its one-sitting throughput numbers — and anything quoting them stays true — rather than being re-measured on a different day. Normal mode runs the same pass inline, so a fresh backfill is complete in one go.

How far back it reaches depends on which benchmark. `bench_matching_engine.cpp` needs `Symbol` (`a925d17`), so it cannot be built against an older engine. `bench_orderbook.cpp` and `bench_flash1_replay.cpp` can: the engine API they exercise is unchanged back to `612785f`, and only book *construction* differs, which `BenchSupport.hpp` absorbs with a `__has_include("types/Symbol.hpp")` guard around `makeOrderBook()`. So a tree with no `CMakePresets.json` takes the script's **legacy path** — flat `bench/` holding only the sources that compile plus everything the replay needs (`Flash1Bench.hpp`, `LatencyHistogram.hpp`, `TscTimer.hpp`, and `Flash1Workload.{hpp,cpp}`, which is standard-library only), a **generated** `bench/CMakeLists.txt`, and a plain `-DCMAKE_BUILD_TYPE=Release` build that is sanitizer-free because `debug_options` gates every sanitizer behind `$<$<CONFIG:Debug>>`. The historical `CMakeLists.txt` has to be replaced rather than reused because it names `bench_matching_engine.cpp` and links `benchmark::benchmark_main`, while `--hist-json` is parsed by our own `bench_main.cpp`; it is generated from HEAD's settings (same googlebenchmark v1.9.5 pin, same `-O3 -march=native`) so it cannot drift from the modern path. Those commits get a reduced 9-benchmark OrderBook suite covering every curated `HISTORY_LATENCY_NS` metric plus `BM_MixedWorkload_SteadyState`, *and* the full latency distribution; only `BM_Engine_MultiBook_SteadyState` is missing from those trend points. flash1 runs there through the tree's own `run_flash1.sh`, which needs no presets.

The guard is legitimate rather than a fudge because it touches only fixture construction, never a timed region — the operations measured stay identical, which is the rule the whole backfill design exists to protect. The replay benchmark qualifies for a second reason: `replayStream` uses only `addOrder`, `removeOrder` and `Fill`, never `buys()`/`sells()`, so it is layout-independent in a way the flash1 *adapter* is not. Note `restingBuyIds` returns worst-price-first on pre-`586ecc6` trees; both callers use it as an unordered pool, and the two `_AtDepth` benchmarks address levels by *price*, which is exactly what makes them comparable across the reversal.

**The score is the worst-case scenario, not the average.** Baseline (WSL2, July 2026): normal 1.91 M/s, static 1.12, swing-25 0.16, swing-40 0.092, flash-crash 0.059 — so 0.059 M/s. The collapse on volatile scenarios is attributed to the vector book's linear level scans.

**These baseline numbers are known to be low, and are deliberately left as-is.** They are an early-history snapshot, not a current measurement — as of July 2026 flash-crash measures ~4.2 M/s, ~70× the figure above, and the volatile-scenario collapse described just above no longer reproduces. So **beating the baseline by one or two orders of magnitude is expected, not a red flag** — in particular it does not mean a change has broken the harness into a fast failure path. Check that the usual way (`run_flash1.sh audit <scenario>` → `Status: PASS` with a matching hash, `Verdict: VALID`); that is the real correctness gate. To attribute a throughput change, compare against a build of the parent commit, not against these figures. Treat `BASELINE_MPS` in `plot_bench.py` the same way: a floor marker, not a target.

### flash1 per-operation latency distribution

`bench/google/bench_flash1_replay.cpp` replays the flash1 order stream through one `OrderBook`, times **every message individually**, and reports a distribution (x = time of one operation, y = frequency) rather than a mean — `flash1_latency.png`, plus a `--hist-json` sidecar embedded in the record under the additive `flash1_latency` key. Opt-in via `--benchmark_filter='^BM_Flash1_'`; self-skips when `external/` is missing. Full detail in `docs/BENCHMARKING.md`; the four things that matter:

- It **deliberately breaks rule 2 of `BenchSupport.hpp`** (no clocks in the timed region) because here the timing *is* the measurement. The tax is measured, not assumed: `TscTimer.hpp` publishes the empty `rdtsc`-pair distribution as a "timer floor", and every benchmark has a `_NoTiming` twin with the instrumentation compiled out. **The ns/op this benchmark prints is instrumented** — the twin beside it is the real cost, and the gap is large (~+90% on `normal`) because the fences also forbid cross-operation overlap.
- Registered with **`->Iterations(1)`**, which short-circuits Google Benchmark's ramp so one repetition is exactly one stream replay. Without it, samples from the discarded warm-up trials blend into the published histogram. Beware that this also **suffixes the registered names** with `/iterations:1`, so an end-anchored filter like `'^BM_Flash1_Replay/normal$'` silently matches nothing; the unanchored `'^BM_Flash1_'` both pipelines use is unaffected.
- Replay semantics are **byte-identical to `bench/flash1/adapter.cpp`** (price flip, explicit-id `Order` ctor, IOC residual pull, modify as remove + re-add). Do not change one without the other.
- The gate is the **reject counts**, not a hash: zero rejected cancels means the stream never replayed (the generator plants ~2% duplicates), a flood means a fast failure path, and both `SkipWithError`. Correctness itself stays with `run_flash1.sh audit`.

It is available for *historical* commits too, via `bench_backfill.sh --hist-only` — `replayStream` touches no ordering-dependent API, so one identical instrument runs at every point in the range.

On WSL2 the CPUID invariant-TSC bit is masked, so `TscTimer.hpp` accepts kernel corroboration (`tsc_known_freq`) and records which evidence it used; with none it publishes **ticks** and labels the chart accordingly. The TSC also steps ~39 counts at a time here, so the instrument's real resolution is ~10 ns — reported as `timer.resolution` and used to pick display bins.

Formatting: `.clang-format` is `BasedOnStyle: Google` (2-space indent). Run `clang-format -i` on changed files.

## Architecture

Two namespaces: `Exchange::Types` (value types in `include/types/`) and `Exchange::Engine` (logic in `include/engine/` + `src/engine/`). Engine headers pull the value types in with a `using namespace Exchange::Types;` *inside* `namespace Exchange::Engine` — never a using-directive at file scope, which would leak into every TU that includes the header.

### Strong-typedef value types (`include/types/`)
Every domain scalar is a distinct struct wrapping a raw underlying `T` — an integer (`OrderId`, `OrderPrice`, `OrderQuantity`, `OrderBookId`), a `time_point` (`OrderTime`), or a fixed-size char array (`Symbol`) — plus the `OrderSide` and `EngineError` enums. They are **not** interchangeable with their underlying `T` — construction is `explicit`, comparison is via defaulted `operator<=>`, and only `OrderQuantity` defines arithmetic. `OrderId`/`OrderBookId`/`Symbol` ship `std::hash` specializations so they can key `unordered_map`. There is no umbrella header; consumers include individual headers by path (`#include "types/OrderId.hpp"`). When adding a field, follow this pattern rather than passing bare `uint64_t`.

`Symbol` (`include/types/Symbol.hpp`) is the odd one out: a ticker held inline as a zero-padded `std::array<char, 8>` (`kMaxLength`) rather than a `std::string`, so it is trivially copyable, never allocates, and hashes as a single `std::bit_cast<uint64_t>`. The zero padding is load-bearing — it is what makes `operator==` and `std::hash` agree for tickers shorter than 8 chars, so **no constructor may name `value` in a mem-init-list** (that would bypass the `T value{}` NSDMI). The explicit `std::string_view` constructor treats `size() <= kMaxLength` as a caller-owned precondition; `Symbol::tryMake` is the validating path, returning `unexpected(SymbolTooLong)`. `view()` returns a `string_view` sized by scanning to the first `'\0'`, since a full 8-char ticker has no terminator. A block of `static_assert`s in the header pins these invariants.

IDs are assigned by a **`static inline instance_count` counter** on `Order` and `OrderBook` — every constructed `Order`/`OrderBook` auto-increments a global counter. IDs are process-wide monotonic, not per-book, and not user-supplied.

### Layering
- **`Order`** — a plain aggregate (price/time/quantity/side + id). Copyable/movable; `newOrderWithQuantity` returns a copy with an adjusted quantity.
- **`PriceLevel`** — `{ OrderPrice price; std::vector<Order> orders; }`. Orders within a level are time-ordered (FIFO) by insertion.
- **`OrderBook`** (`src/engine/OrderBook.cpp`) — owns two `std::vector<PriceLevel>` (`m_buy_levels`, `m_sell_levels`) kept **sorted worst-price first**: buys ascending, sells descending, so the best level is always `back()` on both sides. That orientation is deliberate — matching consumes from the best end, so a sweep erases a *suffix* and moves no other element, and a new best price is a `push_back`. Anything wanting price priority must walk these in reverse (`MarketDataPublisher::readWindow`, the flash1 adapter's best-bid/ask queries). Move-only, and **not default-constructible**: the sole constructor is `explicit OrderBook(Symbol)`, so every book names the one instrument it trades (`symbol()`). The id is still auto-assigned, never caller-supplied. Core operations:
  - `addOrder` matches the incoming (aggressing) order against the opposite side, then rests any remainder. Matching walks levels from the **back** (best price) towards the front and **breaks early** as soon as a level's best order fails the price predicate (`m_match_buy_aggressor` / `m_match_sell_aggressor`); the fully-consumed levels are then dropped as a single suffix erase.
  - `removeOrder` / `modifyOrder` — `modifyOrder` is currently implemented as remove-then-re-add (loses time priority by design).
  - A `std::unordered_map<OrderId, {OrderSide, OrderPrice}>` (`m_order_id_to_side_and_price`) lets removal locate an order's level without scanning both sides.
  - Side-generic traversal is done with **templated-on-`OrderSide`** helpers (`priceLevelIterator`, `tryInsertPriceLevel`) and a single `priceLevelIteratorImpl` using deducing-`this` to share const/non-const bodies.
- **`MatchingEngine`** (`src/engine/MatchingEngine.cpp`) — routes by `OrderBookId` over `unordered_map<OrderBookId, OrderBook>`, plus two secondary indexes: `OrderId -> OrderBookId` so order operations can be addressed by order id alone, and `Symbol -> OrderBookId` so a book can be addressed by ticker. Public methods return `std::expected<..., EngineError>` and compose via `.and_then(...)`; `getOrderBook` has const/non-const × by-order-id/by-book-id/by-symbol overloads, all delegating to a templated `getOrderBookImpl` (one overload per key type — they never collide, since the three key types are unrelated classes with `explicit` constructors).
  - `addOrderBook(OrderBook&&)` registers a book under **its own** symbol, returning `expected<OrderBookId, EngineError>`; a symbol already on file is rejected with `DuplicateSymbol` rather than replacing the live book. Both indexes use `try_emplace`, never `insert_or_assign`, so a registration can never silently orphan the order ids pointing at a replaced book.
  - **Symbols resolve, they do not route.** `resolve(Symbol) -> expected<OrderBookId, EngineError>` (or a `getOrderBook(Symbol)` lookup) is the API-boundary entry point; `addOrder` remains `OrderBookId`-addressed only, and deliberately has **no `Symbol` overload**, so symbol hashing can never creep onto the matching hot path. A symbol is a property of the *book*, not of an `Order` — `Order` carries no symbol.

### Error handling
Recoverable failures use `std::expected<T, EngineError>` (never exceptions). `EngineError` is `{ Success, OrderNotFound, OrderBookNotFound, SymbolNotFound, DuplicateSymbol, SymbolTooLong }`. Propagate with `std::unexpected(...)` and chain with `and_then`, matching the existing style.

## Networking

There is currently no networking layer. The user is **writing it by hand** as a learning exercise. An earlier AI-written version lives on the `ai-networking` branch as an answer key.

- Unlike the engine, the networking layer **has tests**, in GoogleTest (pinned `v1.18.0` via FetchContent in `tests/CMakeLists.txt`). Layout: one `tests/net/<Unit>Test.cpp` per header under `include/net/` (`SocketTest`, `EndpointTest`, `NetErrorTest`), plus `ConnectionTest.cpp` for multi-socket integration behaviour; a new unit gets a new file, and a file splits when it grows, not before. Shared helpers are in `tests/net/NetTestSupport.hpp`: `succeeded(r)` / `failsWith(r, op, errno)` (use as `ASSERT_TRUE(succeeded(r))`), kernel-side probes (`isOpen`, `kernelPort`, ...) that check `Socket` independently of its own reporting, and ADL `PrintTo` overloads so failures print `127.0.0.1:8080` and formatted `NetError`s. All files build into one `net_tests` binary; `gtest_discover_tests` (`DISCOVERY_MODE PRE_TEST`) registers each `TEST` with ctest, which runs each in its own process. Run with `ctest --preset debug` (or `tsan` / `release`); `-R <regex>` to select.
- `src/net/net_smoke.cpp` is a **smoke test only** — one hand-rolled happy path (listen, connect, accept, endpoints agree), exiting non-zero at the first failure. Detailed and error-path behaviour belongs in `tests/net/`, not there.
- Do **not** write, scaffold or generate networking code unless the user explicitly asks for it. Explaining concepts, reviewing code the user wrote, and answering questions are fine.
- Don't pull designs from `ai-networking` into `main` unprompted. If the user asks how the old version did something, `git show ai-networking:<path>` is the way to look.

## Engine changes

`bench/flash1/adapter.cpp` compiles against `OrderBook.hpp`, `Order.hpp`, `PriceLevel.hpp` and `Symbol.hpp`, so changes there can break the harness. Every engine change gets `scripts/run_flash1.sh audit` on all five scenarios before merge.

## Conventions

- Members prefixed `m_`; templated free functions and helpers stay in the header when they must be visible to callers.
- Prefer moving `Order&&` through the API; the engine takes ownership.
- The matching loop assumes `addOrder` is called with non-decreasing `time` (FIFO time priority relies on it) and positive quantity — noted in the source comments; preserve these invariants.
