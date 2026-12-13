# Utils

[![CI](https://github.com/lazyGeeek/Utils/actions/workflows/ci.yml/badge.svg)](https://github.com/lazyGeeek/Utils/actions/workflows/ci.yml)

A C++23 shared library of cross-cutting utilities: event dispatching, a
service locator, logging, timing, path helpers and random numbers.

---

## Table of Contents

- [Overview](#overview)
- [Requirements](#requirements)
- [Getting Started](#getting-started)
  - [1. Configure and Build](#1-configure-and-build)
  - [2. Run Tests](#2-run-tests)
- [Usage](#usage)
  - [Event Dispatching](#event-dispatching)
  - [Service Locator](#service-locator)
  - [Logging](#logging)
  - [Timing](#timing)
  - [Path Parsing](#path-parsing)
  - [Random Numbers](#random-numbers)
- [Configuration](#configuration)
- [Project Structure](#project-structure)
- [Continuous Integration](#continuous-integration)
- [Dependencies](#dependencies)

---

## Overview

Utils has no dependencies besides the standard library. Each part is
independent; only `GlobalClock` is also a service for the locator.

```mermaid
flowchart LR
    App["Application"] --> ED["Eventing::EventDispatcher"]
    App --> SL["Services::ServiceLocator"]
    App --> LG["Logs::Logger"]
    App --> TM["Time: GlobalClock, Timer, TickClock, Date"]
    App --> MISC["GetFileName, GetRandom"]
    SL --> GC["GlobalClock (IService)"]
```

| Type | Header | Role |
| --- | --- | --- |
| `Utils::Eventing::EventDispatcher<Args...>` | `utils/eventing/event_dispatcher.hpp` | Thread-safe typed listeners. |
| `Utils::Services::ServiceLocator` | `utils/services/service_locator.hpp` | Creates, shares and removes services by type. |
| `Utils::Services::IService` | `utils/services/service_interface.hpp` | Base of every service. |
| `Utils::Logs::Logger` | `utils/logs/logger.hpp` | Thread-safe logger to the console, a file and a callback. |
| `Utils::Logs::ELogLevel` | `utils/logs/log_level.hpp` | `Info`, `Debug`, `Warning`, `Error`. |
| `Utils::Time::GlobalClock` | `utils/time/global_clock.hpp` | Frame delta and time since start. |
| `Utils::Time::Timer` | `utils/time/timer.hpp` | Elapsed time from a start point. |
| `Utils::Time::TickClock` | `utils/time/tick_clock.hpp` | CPU counter for very short durations. |
| `Utils::Time::GetNow` and others | `utils/time/date.hpp` | UTC date and time formatting. |
| `Utils::NonCopyable` | `utils/non_copyable.hpp` | Base that deletes copy and move. |
| `Utils::GetFileName` | `utils/path_parser.hpp` | File name without its last extension. |
| `Utils::GetRandom` | `utils/random.hpp` | Thread-local uniform random numbers. |

Design and internals are described in [docs/Architecture.md](docs/Architecture.md).

---

## Requirements

| Tool | Version |
| --- | --- |
| **CMake** | ≥ 3.25 |
| **C++ compiler** | Clang with C++23 support (CI: Clang 21), including sanitizer and coverage runtimes for those presets |
| **clang-tidy** | Any recent version; runs in Debug builds |
| **Build generator** | Ninja |

On Windows, the Visual Studio headers set a minimum Clang version. For
example, MSVC 14.52 needs Clang 22 or newer.

GoogleTest is downloaded automatically when tests are enabled, unless it is
already installed.

---

## Getting Started

### 1. Configure and Build

Utils uses [CMake presets](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html):

```sh
cmake --preset debug
cmake --build --preset debug
```

| Preset | Build type | Purpose |
| --- | --- | --- |
| `debug` | Debug | Everyday development (strict warnings, clang-tidy) |
| `release` | Release | Optimized build, without clang-tidy |
| `tests` | Debug | Unit tests |
| `asan` | Debug | Unit tests with ASan and UBSan |
| `tsan` | Debug | Unit tests with TSan |
| `coverage` | Debug | Unit tests with coverage data |

Binaries go to `bin/<arch>/<os>/<config>`, for example `bin/x86_64/linux/Debug`.
Test and instrumented builds add a suffix (`Debug-tests`, `Debug-asan`, ...), so
presets don't overwrite each other's files.

### 2. Run Tests

```sh
cmake --preset tests
cmake --build --preset tests
ctest --preset tests
```

Replace `tests` with `asan`, `tsan` or `coverage` to run the same tests
instrumented. With the `coverage` preset, turn the `.gcda` files into a report
with [gcovr](https://gcovr.com):

```sh
gcovr --gcov-executable "llvm-cov gcov" --filter src/ build/coverage
```

---

## Usage

Link against the `Utils` target (alias `Utils::Utils`) and include headers
from `include/`.

### Event Dispatching

`EventDispatcher` is a thread-safe, variadic pub/sub primitive. Subclass it in your own types or use it directly:

```cpp
#include "utils/eventing/event_dispatcher.hpp"

class GameEvents : public Utils::Eventing::EventDispatcher<int, const std::string&>
{
public:
    void OnScoreChanged(int score, const std::string& player)
    {
        Invoke(score, player);
    }
};

GameEvents events;

auto id = events.AddListener([](int score, const std::string& player) {
    // React to score change
});

events.OnScoreChanged(100, "Alice");
events.RemoveListener(id);
```

Listeners are identified by `ListenerID` and invoked outside the internal lock, so callbacks can safely register or remove other listeners.

Every listener receives the same arguments as `const`, so one listener cannot change them for the others. To let listeners modify an argument, use a reference type such as `EventDispatcher<int&>`.

### Service Locator

Register and retrieve services that implement `IService`:

```cpp
#include "utils/services/service_locator.hpp"
#include "utils/time/global_clock.hpp"

// Register (creates on first call)
Utils::Services::ServiceLocator::Provide<Utils::Time::GlobalClock>();

// Retrieve elsewhere in the engine
auto clock = Utils::Services::ServiceLocator::Get<Utils::Time::GlobalClock>();
clock->Start();
clock->UpdateDelta();
double dt = clock->GetDeltaMillisec();
```

`Provide` returns the existing instance if the service is already registered. `UnregisterService` removes it by type.

`Provide` and `Get` return a `std::shared_ptr`, so a service stays alive while something still uses it, even after it is unregistered.

All three can be called from several threads at once. This protects the locator only: a service used by several threads needs its own locking, as `GlobalClock` has.

Services that need each other in their constructors cannot be created. `Provide` throws `std::logic_error` in that case, also when different threads create them.

### Logging

`Logger` writes formatted messages to the console, a file and a callback. The console is on by default, the other two are optional:

```cpp
#include "utils/logs/logger.hpp"

Utils::Logs::Logger logger;

// Appends to the file; pass false as the second argument to overwrite it.
if (!logger.SetFile("engine.log"))
    logger.Warning("Could not open the log file");

logger.SetCallback([](std::string_view line) {
    // For example, show the line in an in-game console
});

logger.Info("Loaded {} textures in {:.1f} ms", 42, 3.14);
logger.Error("Missing shader: {}", "water.frag");
// [2026-06-30 14:32:05.231] [ERROR] Missing shader: water.frag

logger.EnableConsole(false);
logger.SetMinLogLevel(Utils::Logs::ELogLevel::Warning); // Warning and Error only
```

- Messages use [`std::format`](https://en.cppreference.com/w/cpp/utility/format/spec) syntax. Format strings are checked at runtime, and an invalid one throws `std::format_error`.
- Timestamps are in UTC. Console lines are colored by level.
- The levels, from lowest to highest, are `Info`, `Debug`, `Warning` and `Error`. `Info` is below `Debug`, so setting the minimum to `Debug` hides `Info` messages.
- A logger can be used from several threads at once. The callback may log too, but must not do so every time, because each message calls it again.

### Timing

**GlobalClock** — frame delta and elapsed time since start:

```cpp
#include "utils/time/global_clock.hpp"

Utils::Time::GlobalClock clock;
clock.Start();

while (running)
{
    clock.UpdateDelta();
    double deltaMs = clock.GetDeltaMillisec();
    double elapsedMs = clock.GetDurationMillisec();
}
```

**Timer** — measure elapsed time from a start point:

```cpp
#include "utils/time/timer.hpp"

Utils::Time::Timer timer;
timer.Start();
// ... work ...
int64_t elapsedMs = timer.GetMilliseconds();
```

**Date and time** — wall-clock formatting, in UTC:

```cpp
#include "utils/time/date.hpp"

auto now = Utils::Time::GetNow();
std::string date = Utils::Time::GetDate();           // e.g. "2026-06-30"
std::string time = Utils::Time::GetTime();           // e.g. "14:32:05"
std::string stamp = Utils::Time::GetDateAndTime();  // e.g. 2026-06-30 14:32:05.231
```

**TickClock** — reads the CPU counter, for very short durations:

```cpp
#include "utils/time/tick_clock.hpp"

const auto begin = Utils::Time::ClockSample::Take();
const uint64_t start = Utils::Time::TickClock::Now();
// ... work ...
const uint64_t ticks = Utils::Time::TickClock::Now() - start;
const auto end = Utils::Time::ClockSample::Take();

// Take the two samples at least some milliseconds apart.
double ns = Utils::Time::TickConverter(begin, end).ToNanoseconds(ticks);
```

### Path Parsing

```cpp
#include "utils/path_parser.hpp"

std::string name = Utils::GetFileName(std::filesystem::path("assets/textures/albedo.png"));
// Returns "albedo" (without the last extension)
```

### Random Numbers

Thread-local Mersenne Twister with uniform distribution:

```cpp
#include "utils/random.hpp"

int roll = Utils::GetRandom(1, 6);
float value = Utils::GetRandom(0.0f, 1.0f);
```

---

## Configuration

| CMake option | Default | Description |
| --- | --- | --- |
| `UTILS_STRICT` | `ON` when top-level | Warnings as errors; clang-tidy in Debug. |
| `BUILD_TESTING` | `OFF` | Build the GoogleTest suite (set by the test presets). |
| `ENABLE_ASAN` / `ENABLE_TSAN` / `ENABLE_COVERAGE` | `OFF` | Instrumentation (set by the presets). |

### As a Subproject

A parent project adds Utils with `add_subdirectory(Utils)`. As a subproject,
Utils uses the parent's compiler, generator and output directories, doesn't
build its tests, and doesn't enforce `UTILS_STRICT` unless the parent sets it.

```cmake
add_subdirectory(Utils)
target_link_libraries(MyApp PRIVATE Utils::Utils)
```

---

## Project Structure

```
Utils/
├── .github/workflows/ci.yml   CI: build, clang-tidy, tests (+ASan, TSan, coverage), formatting
├── cmake/
│   ├── UtilsCheckTools.cmake          Checks for Ninja, Clang, clang-tidy, runtimes
│   ├── UtilsOutputDirectories.cmake   bin/<arch>/<os>/<config>
│   ├── UtilsProjectOptions.cmake      Warnings, clang-tidy, sanitizers, coverage
│   └── UtilsRemoveCoverageData.cmake  Deletes stale .gcda files before linking
├── docs/Architecture.md       Design and internals
├── include/utils/             Public headers
│   ├── non_copyable.hpp, path_parser.hpp, random.hpp
│   ├── eventing/              EventDispatcher
│   ├── logs/                  Logger, ELogLevel
│   ├── services/              ServiceLocator, IService
│   └── time/                  GlobalClock, Timer, TickClock, Date, chrono helpers
├── src/                       Implementation (mirrors include/utils)
├── tests/                     GoogleTest suite (mirrors src)
├── CMakeLists.txt
└── CMakePresets.json
```

New `.cpp` files in `src/` and `tests/` are picked up automatically.

---

## Continuous Integration

[`.github/workflows/ci.yml`](.github/workflows/ci.yml) runs on Ubuntu 24.04
with Clang 21, and on Windows with the latest LLVM:

| Job | What it does |
| --- | --- |
| `tests` | Debug build with clang-tidy and `-Werror`; all tests (Ubuntu and Windows). |
| `asan` | The same, under ASan and UBSan. |
| `tsan` | The same, under TSan. |
| `coverage` | The same, with coverage; the HTML report is uploaded as an artifact. |
| `release` | Optimized build (Ubuntu and Windows). |
| `clang-format` | Checks formatting against `.clang-format`. |

---

## Dependencies

| Dependency | Version | Role |
| --- | --- | --- |
| [GoogleTest](https://github.com/google/googletest) | 1.17.0 | Unit tests (`FetchContent`) |
