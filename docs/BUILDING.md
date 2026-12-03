# Building

Everything is driven through `CMakePresets.json`. There are three build trees,
one per configuration, and each is addressed **by its preset name** — never by
an ad-hoc `-B` path.

- [Prerequisites](#prerequisites)
- [Quick start](#quick-start)
- [The three trees](#the-three-trees)
- [Build presets](#build-presets)
- [Where binaries land](#where-binaries-land)
- [Debug vs Release: which to use when](#debug-vs-release-which-to-use-when)
- [Options](#options)
- [Formatting](#formatting)
- [Troubleshooting](#troubleshooting)

## Prerequisites

| Tool | Needed for | Notes |
|---|---|---|
| **g++ 16+** | everything | C++26: `std::expected`, `std::print`, `std::function_ref`, deducing `this`, and static reflection (`-freflection`, `<meta>`). The presets pin `g++-16`; configure fails fast if the compiler lacks reflection. |
| **CMake 4.3.3+** | everything | `cmake_minimum_required(VERSION 4.3.3)`. |
| **Ninja** | everything | All presets pin the Ninja generator. |
| **Boost headers 1.83+** | the flash1 harness | `apt install libboost-dev`. |
| **`uv`** | benchmark plots | Python deps are declared inline (PEP 723); no venv to manage. |
| **python3 3.8+** | the flash1 harness | Only for `scripts/fetch_harness.sh`. |

## Quick start

```bash
# Configure once per tree (re-running is idempotent and cheap)
cmake --preset debug
cmake --preset release

# Build everything
cmake --build --preset debug
cmake --build --preset release
```

`cmake --preset` resolves `CMakePresets.json` from the **current working
directory**, so run these from the repo root. (Scripts that may be invoked from
anywhere `cd` to the root themselves.)

## The three trees

Each tree is **single-config**: artifacts land directly in the tree with no
per-config subdirectory, and `--config` is never used. Passing `--config` to a
single-config tree is silently ignored, which is exactly the failure this layout
exists to prevent.

| Preset | Tree | Flags | Use it for |
|---|---|---|---|
| `debug` | `build/debug/` | `-Og -g3`, ASan + UBSan + LSan, `_GLIBCXX_ASSERTIONS`, `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` | Day-to-day development. The default. |
| `tsan` | `build/tsan/` | `-Og -g3`, ThreadSanitizer, `_GLIBCXX_ASSERTIONS` | Anything multi-threaded. TSan cannot coexist with ASan, hence a separate tree. |
| `release` | `build/release/` | `-O3`, no sanitizers | The **only** config perf numbers may come from. Also what the flash1 adapter ships as. |

Which sanitizers the Debug config carries is chosen by the `EXCHANGE_SANITIZER`
cache variable (`address` | `thread` | `none`); the `debug` and `tsan` presets
just pin it to different values.

```bash
cmake --preset tsan
cmake --build --preset tsan
```

## Build presets

`cmake --build --preset <name>` — the first three build everything in their
tree, the rest build a single target.

| Preset | Config | Builds |
|---|---|---|
| `debug` | Debug+ASan | everything |
| `tsan` | Debug+TSan | everything |
| `release` | Release | everything |
| `bench` | Release | `exchange_bench` (Google Benchmark suite) |
| `flash1` | Release | `flash1_adapter` (the conformance harness adapter) |
| `smoke` | Debug+ASan | `net_smoke` (networking smoke test) |
| `tests` | Debug+ASan | `net_tests` (networking GoogleTest suite) |

The networking tests run through **test presets**, one per tree:
`ctest --preset debug` (also `tsan`, `release`).

## Where binaries land

Relative to the tree root (`build/debug/`, `build/tsan/`, `build/release/`):

```
app                                # engine smoke test (src/main.cpp)
src/net/net_smoke                  # networking smoke test
tests/net/net_tests                # networking tests (GoogleTest; run via ctest)
bench/google/exchange_bench        # Google Benchmark microbenchmarks
flash1_adapter.so                  # Release only, via scripts/run_flash1.sh build
```

So, for example: `./build/debug/app`,
`./build/release/bench/google/exchange_bench`.

## Debug vs Release: which to use when

**Develop in Debug.** The sanitizers plus `_GLIBCXX_ASSERTIONS` are what catch the
bugs, and the engine has no unit-test suite to catch them instead. (Not
`_GLIBCXX_DEBUG`: libstdc++'s debug-mode iterators are not consteval-safe, so
`<meta>` fails to compile under it with GCC 16.)

**Benchmark in Release, always.** `exchange_bench` sets `-O3 -march=native` on
itself in every config, but it links `engine`, which propagates `debug_options`
as a PUBLIC dependency — so a bench binary built in `build/debug/` is still
sanitized and still carries `_GLIBCXX_ASSERTIONS`. Optimized *and* sanitized numbers
are meaningless.

**`flash1_adapter`** is deliberately sanitizer-free in *any* config: it compiles
`OrderBook.cpp` directly rather than linking `engine`, so `debug_options` never
reaches it and harness numbers never depend on how some tree happens to be
configured. Don't copy that trick into anything else that links `engine` —
mixing `debug_options` and non-`debug_options` TUs is an ODR hazard whenever
the Debug flags change container layouts (as `_GLIBCXX_DEBUG` would).

## Options

| Variable | Default | Meaning |
|---|---|---|
| `EXCHANGE_SANITIZER` | `address` | Sanitizer set for the Debug config: `address` \| `thread` \| `none`. |

## Formatting

`.clang-format` is `BasedOnStyle: Google` (2-space indent). Run
`clang-format -i` on changed files.

## Troubleshooting

**Stale tree / wrong compiler picked up** — delete the tree and re-configure:
`rm -rf build/debug && cmake --preset debug`. The preset pins the generator and
config, so a re-configure over an existing tree is otherwise safe.

**`-freflection` / `<meta>` errors, or "lacks C++26 reflection" at configure**
— the tree was configured with an older compiler (CMake caches it on first
configure). `cmake --preset <name> --fresh` picks up the preset's `g++-16`.

**clangd flags `^^` / `template for`** — clang has no P2996 yet. Fence
reflecting code with `#ifndef __clangd__` (`.clangd` defines it and strips
`-freflection`).

**`compile_commands.json`** is a symlink at the repo root pointing at
`build/debug/compile_commands.json`, for clangd. Configure the `debug` tree at
least once or the symlink dangles.
