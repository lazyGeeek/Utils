# Utils

A modern C++23 shared library of cross-cutting utilities for game engines and graphics applications. Utils provides event dispatching, dependency injection, logging, timing, path helpers, and small foundational types — designed to be linked into any engine module that needs them.

---

## Table of Contents

- [Architecture](#architecture)
- [Requirements](#requirements)
- [Getting Started](#getting-started)
  - [1. Configure the Project](#1-configure-the-project)
  - [2. Build the Library](#2-build-the-library)
  - [3. Run Tests](#3-run-tests)
- [Usage](#usage)
  - [Event Dispatching](#event-dispatching)
  - [Service Locator](#service-locator)
  - [Logging](#logging)
  - [Timing](#timing)
  - [Threading](#threading)
  - [Benchmark](#benchmark)
  - [Path Parsing](#path-parsing)
  - [Random Numbers](#random-numbers)
- [Project Structure](#project-structure)
- [Tested Platforms](#tested-platforms)
- [Dependencies](#dependencies)

---

## Architecture

```mermaid
flowchart TB
    subgraph Application
        App[Your Engine / Application]
    end

    subgraph UtilsLibrary["Utils Library"]
        ED["Eventing::EventDispatcher"]
        SL["Services::ServiceLocator"]
        LG["Logs::Logger"]
        GC["Time::GlobalClock"]
        TM["Time::Timer / Date"]
        PP["Path Parser"]
        RN["Random"]
    end

    App --> ED
    App --> SL
    App --> LG
    App --> GC
    App --> TM
    App --> PP
    App --> RN
    SL --> GC
```

**Namespace layout:**

| Namespace         | Purpose                                      |
| ----------------- | -------------------------------------------- |
| `Utils`           | Core helpers (`NonCopyable`, `GetRandom`, path parsing) |
| `Utils::Eventing` | Thread-safe, typed event dispatching         |
| `Utils::Services` | Service locator and `IService` interface     |
| `Utils::Logs`     | Thread-safe logger and log levels            |
| `Utils::Time`     | Clocks, timers, and date/time formatting     |
| `Utils::Threading` | Lock-free ring buffer, thread ids, names and CPU time |
| `Utils::Benchmark` | Measures scopes, mutexes, flows and frames across threads, and writes reports ([design](docs/benchmark/architecture.md)) |

---

## Requirements

| Tool                | Version                                  |
| ------------------- | ---------------------------------------- |
| **CMake**           | ≥ 3.27                                   |
| **C++ Compiler**    | Clang 21.1.0 (tested) with C++23 support |
| **Build Generator** | Ninja                                    |
| **clang-tidy**      | Required for Debug builds                |

On Windows, the Visual Studio headers set a minimum Clang version. For example, MSVC 14.52 needs Clang 22 or newer.

The `asan`, `tsan` and `coverage` presets also need the matching Clang runtimes.

---

## Getting Started

### 1. Configure the Project

Utils uses [CMake Presets](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html) for reproducible builds. These configure presets are available:

| Preset     | Build Type | Purpose                                     |
| ---------- | ---------- | ------------------------------------------- |
| `debug`    | Debug      | Development builds with symbols             |
| `release`  | Release    | Optimized production builds, no clang-tidy  |
| `tests`    | Debug      | Unit tests                                  |
| `asan`     | Debug      | Unit tests with ASan and UBSan              |
| `tsan`     | Debug      | Unit tests with TSan, to find data races    |
| `coverage` | Debug      | Unit tests with coverage data               |

Compiler warnings are errors in every preset, and Debug builds also run clang-tidy.

```sh
cmake --preset debug
```

### 2. Build the Library

```sh
cmake --build --preset debug
```

Build artifacts are written to:

```
bin/<architecture>/<os>/<Configuration>/
```

For example, on Windows x64 in Debug mode:

```
bin/amd64/windows/Debug/
├── Utils.dll
└── Utils.lib
```

### 3. Run Tests

```sh
cmake --preset tests
cmake --build --preset tests
ctest --preset tests
```

Replace `tests` with `asan`, `tsan` or `coverage` to run the same tests instrumented.

The test executable (`utils_tests`) and the library are placed in `bin/<arch>/<os>/Debug-<preset>/`, for example `Debug-tests`.

---

## Usage

Link against the `Utils` shared library and include headers from `include/`.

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

### Threading

`SpscRingBuffer` is a queue without locks between exactly two threads: one that pushes and one that consumes. `TryPush` never waits and returns `false` if the buffer is full:

```cpp
#include "utils/threading/spsc_ring_buffer.hpp"

Utils::Threading::SpscRingBuffer<int> buffer(1024);

// Thread 1
if (!buffer.TryPush(42))
    HandleFullBuffer();

// Thread 2
buffer.Consume([](std::span<const int> items) {
    for (int item : items)
        Use(item);
});
```

`GetCurrentThreadId` (`thread_id.hpp`) returns the id that debuggers and other tools show for a thread. `SetCurrentThreadName` and `GetCurrentThreadName` (`thread_name.hpp`) set and read its name. Linux allows 15 bytes, so longer names are shortened there. `GetCurrentThreadCpuTime` and `GetCurrentThreadSwitches` (`thread_usage.hpp`) return how long the thread ran on a CPU, and on Linux how often it gave up the CPU.

### Benchmark

Measures code in programs that link Utils. It is off until `Start`, and then costs about 17 ns for each measured scope; while off, under 1 ns.

```cpp
#include "utils/benchmark/benchmark_manager.hpp"

using namespace Utils::Benchmark;

auto& manager = BenchmarkManager::Get();
auto& update = manager.CreateScope("Update");
auto& queueLock = manager.CreateMutex("Queue");

if (!manager.Start({ .OutputDirectory = "results" }))
    return;

{
    const auto measurement = update.Measure(); // until the end of the block
    auto lock = queueLock.Lock(m_mutex);       // records waits and holds
    ...
}

const auto stopped = manager.Stop(); // results/summary.txt, stats.csv, trace.json
```

`summary.txt` lists the slowest scopes by self time, the call tree, which thread held a mutex while another waited, and warnings about the measurement. `trace.json` opens as a timeline in [Perfetto](https://ui.perfetto.dev). `CreateCpuScope`, `CreateFlow`, `CreateCounter`, `MarkFrame` and `Runner` (micro-benchmarks) are described in the [architecture](docs/benchmark/architecture.md#2-public-api).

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

## Project Structure

```
Utils/
├── include/utils/           # Public API headers
│   ├── benchmark/           # BenchmarkManager, modules, analysis, reports, Runner
│   ├── eventing/            # EventDispatcher
│   ├── logs/                # Logger and log levels
│   ├── services/            # ServiceLocator and IService
│   ├── threading/           # SpscRingBuffer, thread ids, names and CPU time
│   └── time/                # GlobalClock, TickClock, Timer, Date, chrono aliases
├── src/                     # Library implementation
│   ├── benchmark/           # Recorders, collector, capture file, analysis, reports
│   ├── logs/                # Logger
│   ├── services/            # ServiceLocator storage
│   ├── path_parser.cpp
│   ├── threading/           # Thread ids, names and CPU time
│   └── time/                # GlobalClock, TickClock, Timer, Date
├── docs/benchmark/          # Benchmark design documents
├── tests/                   # Google Test suite
├── cmake/                   # Tool checks, output paths, warnings and sanitizers
├── CMakeLists.txt           # Root build definition
└── CMakePresets.json        # Build, test, sanitizer and coverage presets
```

---

## Tested Platforms

| Platform       | Status |
| -------------- | ------ |
| Windows        | Tested |
| Ubuntu         | Tested |

**Toolchain used for validation:**

- Compiler: Clang 21.1.0
- Generator: Ninja
- C++ Standard: C++23
- Unit Testing: Google Test 1.17.0

---

## Dependencies

| Dependency                                          | Version | Role                                            |
| --------------------------------------------------- | ------- | ----------------------------------------------- |
| [Google Test](https://github.com/google/googletest) | 1.17.0  | Unit testing (fetched via CMake `FetchContent`) |

Google Test is downloaded automatically when `BUILD_TESTING` is enabled and it is not already installed. The library itself has no runtime third-party dependencies.
