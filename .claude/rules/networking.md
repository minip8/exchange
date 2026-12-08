---
paths:
  - "include/net/**"
  - "src/net/**"
  - "tests/**"
  - "docs/PROTOCOL.md"
---

# Networking

Reminder: the user writes this layer by hand. Don't write, scaffold or generate networking code unless explicitly asked; reviewing, explaining and answering questions are fine (see CLAUDE.md).

## Tests

- Unlike the engine, the networking layer **has tests**, in GoogleTest (pinned `v1.18.0` via FetchContent in `tests/CMakeLists.txt`).
- Layout: one `tests/net/<Unit>Test.cpp` per header under `include/net/` (`SocketTest`, `EndpointTest`, `NetErrorTest`, `ProtocolTest`), plus `ConnectionTest.cpp` for multi-socket integration behaviour. A new unit gets a new file; a file splits when it grows, not before.
- Shared helpers in `tests/net/NetTestSupport.hpp`: `succeeded(r)` / `failsWith(r, op, errno)` (use as `ASSERT_TRUE(succeeded(r))`), kernel-side probes (`isOpen`, `kernelPort`, ...) that check `Socket` independently of its own reporting, and ADL `PrintTo` overloads so failures print `127.0.0.1:8080` and formatted `NetError`s.
- All files build into one `net_tests` binary; `gtest_discover_tests` (`DISCOVERY_MODE PRE_TEST`) registers each `TEST` with ctest, which runs each in its own process. Run with `ctest --preset debug` (or `tsan` / `release`); `-R <regex>` to select.
- `src/net/net_smoke.cpp` is a **smoke test only** — one hand-rolled happy path (listen, connect, accept, endpoints agree), exiting non-zero at the first failure. Detailed and error-path behaviour belongs in `tests/net/`.
