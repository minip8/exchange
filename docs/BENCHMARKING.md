# Benchmarking

Two things get measured, and they answer different questions:

| Suite | Question | Binary / script |
|---|---|---|
| **Google Benchmark** | how long does one book/engine operation take? | `exchange_bench` |
| **flash1 harness** | is the engine *correct*, and how many messages/s under five volatility regimes? | `scripts/run_flash1.sh` |

Plus a pipeline (`scripts/bench_pipeline.sh`) that runs, records and plots.

> **Always benchmark the Release config.** Every bench target links `engine`,
> which propagates `debug_options` PUBLIC — so a bench built in `build/debug/`
> carries ASan/UBSan/LSan and `_GLIBCXX_ASSERTIONS` even though it also sets
> `-O3 -march=native` on itself. Optimized *and* sanitized numbers are
> meaningless. See [BUILDING.md](BUILDING.md#debug-vs-release-which-to-use-when).

- [Google Benchmark suite](#google-benchmark-suite)
- [The flash1 harness](#the-flash1-harness)
- [The engine benchmark pipeline](#the-engine-benchmark-pipeline)
- [Reading the results](#reading-the-results)

## Google Benchmark suite

Microbenchmarks over `OrderBook` and `MatchingEngine`.
googlebenchmark is pinned via FetchContent by `bench/google/CMakeLists.txt`.

```bash
cmake --build --preset bench
./build/release/bench/google/exchange_bench

# one benchmark, or a family, by regex
./build/release/bench/google/exchange_bench --benchmark_filter='BM_AddOrder.*'

# machine-readable, for regression gating
./build/release/bench/google/exchange_bench --benchmark_format=json > bench_results.json
```

What is in there: `BM_AddOrder_*` (empty book, at depth, matching top-of-book,
sweeping levels), `BM_RemoveOrder_AtDepth`, `BM_MixedWorkload_SteadyState`,
the `BM_GetOrderBook_By{Id,OrderId,Symbol}` lookups, `BM_Engine_AddOrder_Routed`,
and `BM_Engine_MultiBook_SteadyState`.

## The flash1 harness

[flash1-dev/matching-engine-benchmark](https://github.com/flash1-dev/matching-engine-benchmark),
integrated as an external **conformance + throughput** benchmark. This is the
real correctness gate for the engine. The adapter (`bench/flash1/adapter.cpp`)
wraps `OrderBook` directly; harness-supplied ids pass through via the explicit-id
`Order` constructor.

Needs `libboost-dev`, g++ 14+, python3 3.8+. The harness is cloned pinned into a
gitignored `external/`.

```bash
scripts/fetch_harness.sh                 # one-time: clone + build into external/
scripts/run_flash1.sh build              # build adapter.so into build/release/
scripts/run_flash1.sh audit  [scenario]  # correctness + book state audit
scripts/run_flash1.sh perf   [scenario]  # timed run (verifies the hash too)
scripts/run_flash1.sh conformance        # pre-flight conformance check
scripts/run_flash1.sh explain <scenario> # dump canonical output, localize first divergence
scripts/run_flash1.sh challenge          # 10 perf + 1 audit per scenario, worst-case
```

Scenarios: `static | normal | swing-25 | swing-40 | flash-crash`.

`run_flash1.sh build` builds `flash1_adapter` via the `release` preset, so the
adapter path is deterministic and perf numbers never depend on how some tree
happens to be configured. The adapter is sanitizer-free in *any* config because
it compiles `OrderBook.cpp` directly instead of linking `engine`.

**When a hash mismatches, reach for `explain <scenario>`** — it dumps the
canonical output and localizes the first divergence.

**Every engine change gets `scripts/run_flash1.sh audit` on all five scenarios
before merge.** `Status: PASS` with a matching hash and `Verdict: VALID` is the
gate. (Phases 0–6 additionally must not touch `OrderBook.hpp`, `Order.hpp`,
`PriceLevel.hpp` or `Symbol.hpp` — the harness compiles against them.)

## The engine benchmark pipeline

`scripts/bench_pipeline.sh` runs the Google Benchmark suite (Release) plus one
flash1 `perf` rep per scenario, writes a timestamped + git-SHA-tagged record JSON
to gitignored `bench/results/<shortsha>/`, and renders PNGs.

**Each measured commit owns a directory.** Its record and its snapshot plots sit
together in `bench/results/<shortsha>/`, so one commit's data can be read on its
own; only the cross-commit trend charts live at the root in
`bench/results/plots/`. A commit measured more than once keeps every record —
they differ by the timestamp in the filename — and the newest drives that
commit's plots.

```bash
scripts/bench_pipeline.sh                 # quick: 5 flash1 perf reps/scenario
scripts/bench_pipeline.sh --full          # 10 reps/scenario, median recorded
scripts/bench_pipeline.sh --skip-flash1   # Google Benchmark suite only
scripts/bench_pipeline.sh --skip-hist     # skip the per-op latency distribution
scripts/bench_pipeline.sh --plot-only     # re-render plots from existing records
```

`--full` is challenge-style scoring, matching `run_challenge.py`'s 10 reps.
Plots: `bench/results/<shortsha>/plots/{flash1,gb,flash1_latency}.png` for the
commit measured, and `bench/results/plots/{flash1_history,gb_history}.png` for
the trend across all of them. `--plot-only` re-renders every commit's snapshots
from its own newest record, then the trend.

Plotting needs `uv`; Python deps are declared inline in `scripts/plot_bench.py`
(PEP 723).

`exchange_bench` is invoked **twice**, and this is not an accident: the default
run carries `--benchmark_filter='-^BM_Flash1_'` (the leading `-` is Google
Benchmark's negative filter) and a second run does only the flash1 replay. They
are different processes so the microbenchmark numbers the pipeline trends are
untouched by a 2M-message stream replay sharing their address space.

## Re-measuring historical commits

`bench_pipeline.sh` always records HEAD at wall-clock now, so it cannot express
"these are commit X's numbers". `scripts/bench_backfill.sh` can: one git worktree
per commit, this tree's benchmark sources copied in, recorded against the
commit's own sha and **commit date** — backdated so the trend chart's x-axis
sorts in commit order.

```bash
scripts/bench_backfill.sh                     # the default commit set
scripts/bench_backfill.sh <sha> [<sha>…]      # specific commits
scripts/bench_backfill.sh --flash1-reps N     # perf reps/scenario (default 5)
scripts/bench_backfill.sh --skip-flash1       # skip the harness perf runs
scripts/bench_backfill.sh --skip-hist         # skip the per-op latency distribution
scripts/bench_backfill.sh --hist-only         # ONLY the distribution, merged in place
```

Run it on an idle machine **in one sitting** — cross-run comparability is the
whole point, and thermal or scheduler drift between commits defeats it.

`--hist-only` exists because the latency distribution is expensive and orthogonal
to the throughput numbers. It builds each tree, runs only the replay pass, and
folds the result into the record that commit already has via
`plot_bench.py --update-hist`. `flash1_latency` is an additive key, which is what
makes merging into an existing record safe — so a set of commits measured
together keeps those throughput numbers, and anything quoting them stays true,
instead of being re-measured on a different day. Normal mode runs the same pass
inline, so a fresh backfill is complete in one go.

The two suites are backfilled on **opposite rules**, and the difference is not
arbitrary. `bench/google/` is copied in from the current tree: the benchmark code
is the measuring instrument, so it must be identical at every point or the trend
compares two instruments and calls the difference a performance change.
`bench/flash1/` is left as each commit found it, because there the instrument is
the external harness and the *adapter* is part of what is measured — it is
coupled to the engine's layout, and pinning HEAD's adapter onto an older engine
would read the worst price as the best one.

The replay benchmark sits on the first rule, and can: `replayStream` uses only
`addOrder`, `removeOrder` and `Fill`, never `buys()`/`sells()`, so it is
layout-independent and one identical instrument runs at every point.

How far back it reaches depends on the benchmark. `bench_matching_engine.cpp`
needs `Symbol` (`a925d17`) and cannot build against an older engine. `bench_orderbook.cpp` and
`bench_flash1_replay.cpp` can — the engine API they use is unchanged back to
`612785f`, and only book *construction* differs, which `BenchSupport.hpp` absorbs
with a `__has_include("types/Symbol.hpp")` guard around `makeOrderBook()`. A tree
with no `CMakePresets.json` therefore takes a **legacy path**: a flat `bench/`, a
`bench/CMakeLists.txt` generated from HEAD's settings (same googlebenchmark pin,
same `-O3 -march=native`, `bench_main.cpp` rather than `benchmark_main` so
`--hist-json` is accepted), and a plain `-DCMAKE_BUILD_TYPE=Release` build that
is sanitizer-free because those trees gate every sanitizer behind
`$<$<CONFIG:Debug>>`. Those commits get a reduced 9-benchmark OrderBook suite
plus the full latency distribution; only `BM_Engine_MultiBook_SteadyState` is
missing from their trend points.

## The flash1 per-operation latency distribution

Everything else in the Google Benchmark suite reports a mean over a synthetic
fixture. `BM_Flash1_Replay/<scenario>` (`bench/google/bench_flash1_replay.cpp`)
instead replays the *actual* flash1 order stream through one `OrderBook`, timing
every message individually, and reports the **distribution**: how long one
operation took, and how often. That is what separates "the median add is 60 ns"
from "one add in a thousand sweeps 40 levels and costs 9 µs".

```bash
cmake --build --preset bench
./build/release/bench/google/exchange_bench \
  --benchmark_filter='^BM_Flash1_' \
  --harness-dir "$PWD/external/matching-engine-benchmark" \
  --hist-json /tmp/hist.json
```

Opt-in, and it self-skips with a clear message when `external/` is absent, so
the flags above are the whole interface. `--hist-count` / `--hist-seed` pick a
different generator stream; `bench_main.cpp` owns these flags, which is why this
binary no longer links `benchmark_main`.

Replay semantics are **byte-identical to `bench/flash1/adapter.cpp`** — the same
price sign-flip, the same explicit-id `Order` constructor, the same IOC residual
pull, modify as remove + re-add. If the two diverge these numbers stop describing
what the conformance harness measures.

Four things are load-bearing:

- **This deliberately breaks rule 2 of `BenchSupport.hpp`** (no clock reads in a
  timed region). Here the per-operation time *is* the measurement. The tax is
  therefore measured rather than assumed, twice over: `TscTimer.hpp` publishes
  the distribution of an empty `rdtsc` start/stop pair (the "timer floor" line on
  the chart — everything left of it is instrument, not engine), and every
  benchmark has a `_NoTiming` twin running the identical replay with the timing
  compiled out. **The ns/op this benchmark reports is instrumented**; the twin
  beside it is the real per-operation cost. Expect a large gap (~+90% on
  `normal`): the fences also forbid the cross-operation overlap the twin enjoys,
  so the twin is a lower bound, not a matched control.
- **Registered with `->Iterations(1)`.** Google Benchmark's default ramp calls the
  body several times with growing iteration counts and keeps only the last;
  samples from those discarded trials would silently blend into the published
  distribution. An explicit iteration count short-circuits the ramp
  (`benchmark_runner.cc:517-521`), so one repetition is exactly one stream replay.
- **The TSC does not advance one count at a time.** On WSL2 here it steps ~39
  counts, so the instrument's real resolution is ~10 ns, not 0.26 ns — reported
  as `timer.resolution` and used by `plot_bench.py` to pick display bins. Without
  it the low end of the histogram is a picket fence of alternating occupied and
  empty buckets. Note also that the CPUID invariant-TSC bit is *masked* under
  Hyper-V, so `TscTimer.hpp` accepts kernel corroboration (`constant_tsc` +
  `nonstop_tsc`, or `tsc_known_freq`) as evidence and records which it used in
  `timer.invariant_evidence`. With no evidence at all it publishes **ticks**, not
  nanoseconds, and says so on the chart — a frequency-scaled TSC gives a
  perfectly plausible shape with a false scale.
- **The gate is the reject counts, not a hash.** Correctness stays with
  `scripts/run_flash1.sh audit`. The generator plants ~2% duplicate cancels and
  stale modifies, so zero rejected cancels means the stream never reached the
  book, and a flood means the run found a fast failure path. Either fails the
  benchmark via `SkipWithError`, as does a backwards TSC delta (a thread
  migration across cores with unsynchronised TSCs).

Reading `flash1_latency.png`: one panel per scenario, one colour per message
kind, log on both axes — the mode is ~1e6 samples and the tail is ~1e0, so on a
linear y the tail is a flat line on the axis. The `static` panel is the
interesting one: with almost nothing crossing, the book grows without bound and
`cancel` develops a second mode two decades right of the first, which is the
vector book's linear level scan made visible.

Sidecar JSON (`--hist-json`) carries full-resolution buckets as `edges` + `counts`
per kind per scenario, plus exact per-kind percentiles; `plot_bench.py --hist-json`
embeds it in the record under `flash1_latency`. That key is additive — records
written before it exist simply lack it, which is why `SCHEMA_VERSION` did not
move.

Being additive is also what lets it arrive late. `plot_bench.py --update-hist
--sha <sha> --hist-json <path>` loads that commit's newest record, fills the key,
rewrites the record **at the same path** and re-renders its plots — no
`--timestamp`, since the record already exists, and no other measurement is
touched. That is the mechanism behind `bench_backfill.sh --hist-only`.

**Quote the `_NoTiming` twin, not the timed row.** The instrumented ns/op runs
10-90% above it, and the gap is not only the two `rdtsc` pairs — the fences also
forbid the compiler from overlapping adjacent operations. The twin is the
engine's number; the timed row is the instrument's. Note the twin is a *lower*
bound for the same reason.

## Reading the results

### The flash1 score is the worst case, not the average

Baseline (WSL2, July 2026): normal 1.91 M/s, static 1.12, swing-25 0.16,
swing-40 0.092, flash-crash 0.059 — so the score is **0.059 M/s**.

**These baseline numbers are known to be low and are deliberately left as-is.**
They are an early-history snapshot, not a current measurement. As of July 2026
flash-crash measures ~4.2 M/s, roughly 70× that figure, and the
volatile-scenario collapse the baseline shows (attributed to the vector book's
linear level scans) no longer reproduces.

So **beating the baseline by one or two orders of magnitude is expected, not a
red flag** — in particular it does not mean a change has broken the harness into
a fast failure path. Check that the usual way:
`scripts/run_flash1.sh audit <scenario>` → `Status: PASS` with a matching hash
and `Verdict: VALID`. That is the real correctness gate.

To attribute a throughput change, **compare against a build of the parent
commit**, not against these figures. `BASELINE_MPS` in `scripts/plot_bench.py`
draws the reference lines and should be treated the same way: a floor marker,
not a target. Keep it in sync with the numbers above if you change either.

### Records

`bench/results/` is gitignored. Records are timestamped and git-SHA-tagged, and
the pipeline marks a run `dirty` if the working tree was not clean — so a
record always says what it was measuring. Each lives in `<shortsha>/` beside the
plots rendered from it; a directory is treated as a commit's iff its name is
exactly seven hex characters, which is what keeps `plots/`, `net/` and
`archive_broken_suite/` out of the history walk as siblings.

Plots reach git only through `scripts/publish_bench_plots.sh`, which copies the
per-commit PNGs into tracked `docs/bench/<shortsha>/` and prints the matching
markdown for [bench/README.md](bench/README.md), the commit-by-commit results
write-up. Publishing is a deliberate step, so a scratch run
never lands in the repo just because it was measured last.
