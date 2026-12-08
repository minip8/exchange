---
paths:
  - "bench/**"
  - "scripts/**"
  - "docs/BENCHMARKING.md"
  - "docs/bench/**"
---

# Benchmarking

`docs/BENCHMARKING.md` is the full reference (suites, pipeline, backfill, latency distribution, reading results). Read it before changing anything under `bench/` or the bench scripts. These are the rules that bite:

## Writing benchmarks

- **Release only.** `exchange_bench` sets `-O3 -march=native`, but links `engine`, which propagates `debug_options` PUBLIC — a bench built in `build/debug/` is optimized *and* sanitized, which is meaningless.
- **Never put `PauseTiming()` in a `for (auto _ : state)` body.** Pause/resume costs ~640 ns, and a fixture declared in the loop body is destroyed after `ResumeTiming()`, so its destructor lands in the timed region (this once made three engine benchmarks all measure `~SeededEngine`). Use **Pattern A** (self-inverse pair) or **Pattern B** (`KeepRunningBatch` + move-assign into a `std::optional` inside the paused region), both documented in `bench/google/BenchSupport.hpp`.
- No clock reads or RNG draws in a timed region — times come from `seqTime`, randomness is pre-generated into a script. The one deliberate exception is `bench_flash1_replay.cpp`, where per-op timing *is* the measurement.
- `bench_flash1_replay.cpp` replay semantics are **byte-identical to `bench/flash1/adapter.cpp`** (price flip, explicit-id `Order` ctor, IOC residual pull, modify as remove + re-add). Change one, change the other.
- Replay benchmarks use `->Iterations(1)`, which suffixes names with `/iterations:1` — an end-anchored filter like `'^BM_Flash1_Replay/normal$'` matches nothing. Use `'^BM_Flash1_'`.
- `BenchSupport.hpp`'s `__has_include("types/Symbol.hpp")` guard around `makeOrderBook()` exists so `bench_backfill.sh` can build old commits. Such shims may touch fixture construction only, never a timed region.

## Reading numbers

- Google Benchmark runs at **1 repetition** in the pipelines, so small cross-record deltas are noise. Confirm with `exchange_bench --benchmark_repetitions=N` before claiming a change.
- Quote the uninstrumented **`_NoTiming` twin**, not the timed replay row (the instrumentation adds 10–90%).
- The flash1 score is the **worst-case scenario**. The baseline in `docs/BENCHMARKING.md` and `BASELINE_MPS` in `scripts/plot_bench.py` is a deliberately stale early-history floor; beating it by 1–2 orders of magnitude is expected, not a broken harness. Attribute changes against a build of the parent commit, and gate correctness with `scripts/run_flash1.sh audit`.
- After changing a benchmark, re-measure history with `scripts/bench_backfill.sh` — records from two versions of a benchmark are not comparable.

## Publishing

`bench/results/` is gitignored. `scripts/publish_bench_plots.sh` copies plots into tracked `docs/bench/<sha>/` and prints the markdown for `docs/bench/README.md`; its `DEFAULT_COMMITS` must match that file's sections (and the table in the top-level `README.md`).
