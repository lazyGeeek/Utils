# Utils Architecture

This document describes how the Utils library is put together: its parts, the
ownership and threading rules, and the build. For building and using the
library, see the [README](../README.md).

## Purpose and scope

Utils is a small set of independent helpers that any C++23 module can link:

- **Eventing**: a typed, thread-safe listener list.
- **Services**: a process-wide service locator keyed by type.
- **Logs**: a thread-safe logger writing to the console, a file and a callback.
- **Time**: a frame clock, timers, a CPU tick counter and UTC formatting.
- **Helpers**: `NonCopyable`, file names from paths, random numbers.

Utils depends only on the standard library.

## Layers

```mermaid
flowchart TB
    App["Application modules"]

    subgraph Utils["Utils library"]
        subgraph Eventing
            ED["EventDispatcher&lt;Args...&gt;"]
        end
        subgraph Services
            SL["ServiceLocator"]
            IS["IService"]
        end
        subgraph Logs
            LG["Logger"]
            LL["ELogLevel"]
        end
        subgraph Time
            GC["GlobalClock"]
            TM["Timer"]
            TC["TickClock, ClockSample, TickConverter"]
            DT["GetNow, GetDate, GetTime"]
        end
        NC["NonCopyable"]
        PP["GetFileName"]
        RN["GetRandom"]
    end

    App --> ED
    App --> SL
    App --> LG
    App --> Time
    App --> PP
    App --> RN
    SL --> IS
    GC -.implements.-> IS
    LG --> DT
    LG --> NC
    GC --> NC
```

| Part | Namespace | Responsibility |
| --- | --- | --- |
| Eventing | `Utils::Eventing` | Add, remove and invoke listeners from any thread. |
| Services | `Utils::Services` | Create each service once, share it, remove it. |
| Logs | `Utils::Logs` | Format, filter by level and write log lines. |
| Time | `Utils::Time` | Frame delta, elapsed time, tick counts, UTC date and time. |
| Helpers | `Utils` | `NonCopyable`, `GetFileName`, `GetRandom`. |

## Source layout

```
include/utils/
├── non_copyable.hpp           NonCopyable: deletes copy and move
├── path_parser.hpp            GetFileName
├── random.hpp                 GetRandom (header only)
├── eventing/
│   └── event_dispatcher.hpp   EventDispatcher, ListenerID (header only)
├── logs/
│   ├── log_level.hpp          ELogLevel
│   └── logger.hpp             Logger
├── services/
│   ├── service_interface.hpp  IService
│   └── service_locator.hpp    ServiceLocator, Service concept
└── time/
    ├── date.hpp               Time, GetNow, GetDate, GetTime, GetDateAndTime
    ├── global_clock.hpp       GlobalClock
    ├── tick_clock.hpp         TickClock, ClockSample, TickConverter
    ├── timer.hpp              Timer
    └── utils.hpp              DurationCast and chrono aliases
src/                           One .cpp per non-template header, same tree
tests/                         GoogleTest suite, same tree
```

Every public header lives under `include/utils/` and is included as
`"utils/<path>.hpp"`. A source file has the same path under `src/`, and its
tests the same path under `tests/` with a `test_` prefix.

## Object model and ownership

```mermaid
classDiagram
    class NonCopyable {
        <<no copy, no move>>
    }
    class IService {
        <<interface>>
    }
    class ServiceLocator {
        +Provide~S~(args...)$ shared_ptr~S~
        +Get~S~()$ shared_ptr~S~
        +UnregisterService~S~()$
    }
    class GlobalClock {
        +Start()
        +UpdateDelta()
        +GetDeltaMillisec() double
        +GetDurationMillisec() double
    }
    class Logger {
        +SetFile(path, append) bool
        +SetCallback(callback)
        +SetMinLogLevel(level)
        +Info/Debug/Warning/Error(fmt, args...)
    }
    class EventDispatcher~Args~ {
        +AddListener(callback) ListenerID
        +RemoveListener(id) bool
        #Invoke(args...)
    }

    IService <|-- GlobalClock
    NonCopyable <|-- GlobalClock
    NonCopyable <|-- Logger
    ServiceLocator o-- IService : shares
```

- **Services are shared.** The locator stores `std::shared_ptr<IService>`.
  `Provide` and `Get` hand out shared pointers, so a service stays alive while
  something uses it, even after `UnregisterService`.
- **Services are created once.** `Provide<S>(args...)` returns the existing
  instance, or constructs one outside the locator's lock. Other threads asking
  for the same type wait for it. A service whose constructor needs itself,
  directly or through other services and threads, makes `Provide` throw
  `std::logic_error` instead of deadlocking.
- **Dispatchers own copies of their callbacks.** `RemoveListener` drops the
  callback; nothing else is owned.
- **Loggers and clocks are not copyable or movable.** They hold mutexes and
  file handles.

## Threading

| Type | Guarantee |
| --- | --- |
| `EventDispatcher` | Add, remove and invoke from any thread. `Invoke` copies the callbacks under the lock and calls them without it, so a listener may add or remove listeners. |
| `ServiceLocator` | `Provide`, `Get` and `UnregisterService` from any thread. Protects the locator only; services lock themselves. |
| `Logger` | Every method from any thread. A recursive mutex lets the callback log, as long as it doesn't log on every call. |
| `GlobalClock` | Every method from any thread. |
| `GetRandom` | One `std::mt19937` per thread, so no locking. |
| `Timer`, `TickClock` | One thread per object. |

## Build structure

```mermaid
flowchart LR
    Src["src/*.cpp"] --> Lib["libUtils (SHARED)"]
    Lib --> Tests["utils_tests"]
    GTest["GoogleTest (FetchContent)"] --> Tests
```

- **Strictness applies to Utils' code only.** `UTILS_STRICT` (on when Utils is
  the top-level project) turns warnings into errors and runs clang-tidy in
  Debug builds on the `Utils` and `utils_tests` targets.
- **Subproject friendly.** As a subdirectory of another project, Utils skips
  the tool checks, the output directory setup and its tests, and uses the
  parent project's settings.
- **Exports.** `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS` exports every symbol from
  the DLL on Windows.

## Testing strategy

| Level | What | Needs |
| --- | --- | --- |
| Unit | Every public type, including concurrent use of the dispatcher, locator, logger and clock. | Nothing |

The `asan`, `tsan` and `coverage` presets run the same suite instrumented. A
coverage build deletes stale `.gcda` files before linking, so rebuilt code
never merges with old data.

## Known constraints

- **One locator per process.** Its storage is a function-local static.
- **Format strings are checked at run time.** An invalid one throws
  `std::format_error`.
- **`Info` is below `Debug`.** Setting the minimum level to `Debug` hides
  `Info` messages.
