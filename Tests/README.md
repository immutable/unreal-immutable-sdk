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
| `client_test.cpp` | Init, consent rules, identify, alias, reset, consent sync retries, flush, restart, queue size, and the wire-contract check on every message type |
| `features_test.cpp` | EraseAndStop, distribution platform |
| `erase_failure_test.cpp` | A file that cannot be deleted (locked queue, identity, sent or dropped files): the error to the game, the marker file, nothing listed is sent or reused, the retry at `Init` and when consent is raised, and a consent record the backend is done with whose file cannot be deleted |
| `extras_test.cpp` | The setup self-check |
| `operating_system_test.cpp` | The userAgent text per platform from fixed engine values, and which time zones are sent |
| `client_behaviour_test.cpp` | Shutdown then re-init, the user getters, the flush result, per-group caps and sampling, level events, button clicks, the duplicate warning |

`fakes.h` holds the clock, ID, file and HTTP fakes. The file fake can lock a path (`undeletable`), refuse to list a folder
(`unreadable_dirs`), fail chosen writes (`fail_write_if`) and watch each delete (`before_remove`). Add a golden fixture when
you add a message shape.

## In-engine tests

`Plugins/ImmutableAudience/Source/ImmutableAudience/Private/Tests/` holds the Automation tests for the Unreal side (the file store, including that a delete and a folder listing answer truthfully, IDs, the settings defaults, the Blueprint surface and the device context text, and on Windows two more: a failed replace keeps the old value, and a locked file reports a failed delete). CI runs
them on Linux (`.github/workflows/unreal-build.yml`) and, on self-hosted Windows and Mac runners
(`.github/workflows/unreal-desktop.yml`, driven by `unreal-ci.ps1` and `unreal-ci.sh`). In the editor, open Session
Frontend > Automation and filter on `Immutable.Audience`.
