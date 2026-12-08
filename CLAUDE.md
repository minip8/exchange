# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Topic-specific guidance lives in **`.claude/rules/`** and loads automatically when you touch matching files: `benchmarking.md` (`bench/`, bench scripts, `docs/bench/`) and `networking.md` (`include/net/`, `src/net/`, `tests/`). Human-facing docs are in `docs/` (`BUILDING.md`, `RUNNING.md`, `BENCHMARKING.md`, `PROTOCOL.md`, and the per-commit results in `docs/bench/README.md`).

## Overview

A limit-order-book matching engine written in **C++26**: single-threaded, in-memory, no persistence. Its correctness gate is the external flash1 conformance harness. A networking front end (`include/net/`, `src/net/`) is being written by hand by the user — see "Networking" below before touching it.

## Build & Run

The build uses **CMake + Ninja** with **g++-16**, driven entirely through `CMakePresets.json`. C++26 (`std::expected`, `std::print`, `std::function_ref`, deducing `this`) and **static reflection** (P2996: `^^`, `[: :]`, `template for`, `<meta>`).

**Reflection** needs GCC 16+ and `-freflection`. The base preset pins `CMAKE_CXX_COMPILER=g++-16` (plain `g++` on this machine is 15), the top-level `CMakeLists.txt` probes for it (`EXCHANGE_HAS_REFLECTION`, fatal if missing) and applies `-freflection` to every target with `CXX_STANDARD >= 26` (GCC rejects it below C++26, and the C++17 googlebenchmark dep inherits directory options). Consequences:
- Debug uses **`_GLIBCXX_ASSERTIONS`, not `_GLIBCXX_DEBUG`**: debug-mode iterators are not consteval-safe so `<meta>` fails to compile, and the macro can't be scoped per-TU (ODR). Revisit when libstdc++ fixes it.
- **clangd (clang 21) has no P2996.** `.clangd` strips `-freflection` and defines `__clangd__`; fence reflecting code with `#ifndef __clangd__` (see `include/utility/EnumToString.hpp`).

Changing the compiler of an existing tree needs `cmake --preset <name> --fresh`.

Three **single-config** trees, each pinned by a preset: `build/debug/` (default — ASan/UBSan/LSan + `_GLIBCXX_ASSERTIONS`), `build/tsan/` (ThreadSanitizer) and `build/release/` (optimized, sanitizer-free; the only config benchmarks may run in). `EXCHANGE_SANITIZER` (`address` | `thread` | `none`) selects Debug's sanitizers. Artifacts land directly in the tree with no per-config subdirectory, and `--config` is never used (silently ignored on a single-config tree). Always address a tree by its preset, never an ad-hoc `-B` path.

```bash
cmake --preset debug                 # configure (once per tree)
cmake --build --preset debug         # also: release, tsan, bench, flash1
./build/debug/app                    # engine smoke test
./build/debug/src/net/net_smoke      # networking smoke test
ctest --preset debug [-R 'SocketTest\.']
```

`cmake --preset` resolves `CMakePresets.json` from the **current working directory**, so scripts that may run from anywhere must `cd` to the repo root first.

The **engine** has **no unit-test suite** and none should be added — its correctness is exercised via `src/main.cpp`, the benchmarks, and the flash1 harness. (The networking layer is the exception; it has GoogleTest tests.) `src/main.cpp` checks with a local `check()` helper rather than `assert`, because Release defines `NDEBUG`; it exits non-zero on failure, so it is usable as a CI step.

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

The user is **writing the networking layer by hand** as a learning exercise (`include/net/`, `src/net/`, `tests/net/`, wire format in `docs/PROTOCOL.md`). An earlier AI-written version lives on the `ai-networking` branch as an answer key.

- Do **not** write, scaffold or generate networking code unless the user explicitly asks for it. Explaining concepts, reviewing code the user wrote, and answering questions are fine.
- Don't pull designs from `ai-networking` into `main` unprompted. If the user asks how the old version did something, `git show ai-networking:<path>` is the way to look.

Test layout and helpers: `.claude/rules/networking.md`.

## Engine changes

`bench/flash1/adapter.cpp` compiles against `OrderBook.hpp`, `Order.hpp`, `PriceLevel.hpp` and `Symbol.hpp`, so changes there can break the harness. Every engine change gets `scripts/run_flash1.sh audit` on all five scenarios before merge — `Status: PASS` with a matching hash and `Verdict: VALID`. `scripts/fetch_harness.sh` clones the harness into gitignored `external/` (one-time); `scripts/run_flash1.sh explain <scenario>` localizes the first divergence when a hash mismatches.

## Conventions

- Members prefixed `m_`; templated free functions and helpers stay in the header when they must be visible to callers.
- Prefer moving `Order&&` through the API; the engine takes ownership.
- The matching loop assumes `addOrder` is called with non-decreasing `time` (FIFO time priority relies on it) and positive quantity — noted in the source comments; preserve these invariants.
