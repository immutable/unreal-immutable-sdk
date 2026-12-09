# Tests

## Audience core (no Unreal Engine needed)

Needs a C++17 compiler. CMake 3.16 or newer is optional.

```bash
Tests/core/run_local.sh
```

That builds the core and the tests with `-std=c++17 -Wall -Wextra -Werror -fno-exceptions` and runs them. With CMake:

```bash
cmake -S Tests/core -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

`Tests/fixtures/` holds golden wire-format messages. A test fails if the core's output differs from a fixture by a
single byte.

| File | Covers |
| --- | --- |
| `message_builder_test.cpp` | Exact wire bytes for track, identify and alias against `fixtures/`; truncation; timestamps |
| `core_test.cpp` | JSON parser, consent and identity stores, sessions, disk queue |
| `transport_test.cpp` | Every HTTP outcome: 2xx with rejections, 4xx, 5xx, 429 with Retry-After, offline, backoff schedule |
| `client_test.cpp` | Init, consent rules, identify, alias, reset, consent sync retries, flush, restart, and the wire-contract check on every message type |
| `attribution_test.cpp` | Mobile attribution rules by consent level |
| `features_test.cpp` | ATT wait, EraseAndStop, deep links (including a percent-encoded `&` and `=` inside one value), distribution platform |
| `extras_test.cpp` | The setup self-check and the status |
| `operating_system_test.cpp` | The userAgent text per platform from fixed engine values, and which time zones are sent |
| `unity_parity_test.cpp` | Shutdown then re-init, the user getters, the flush result, per-group caps and sampling, level events, button clicks, the duplicate warning |

`fakes.h` holds the clock, ID, file and HTTP fakes. Add a golden fixture when you add a message shape.

## In-engine tests

`Plugins/ImmutableAudience/Source/ImmutableAudience/Private/Tests/` holds the Automation tests for the Unreal side (the file store, IDs, the settings defaults, the Blueprint surface and the device context text, and on Windows one more: a failed replace keeps the old value). CI runs
them on Linux (`.github/workflows/unreal-build.yml`) and, on self-hosted Windows and Mac runners
(`.github/workflows/unreal-desktop.yml`, driven by `unreal-ci.ps1` and `unreal-ci.sh`). In the editor, open Session
Frontend > Automation and filter on `Immutable.Audience`.
