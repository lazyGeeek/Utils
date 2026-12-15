# Benchmark Design Decisions

Each entry has the choice, the reason, and what it costs. The overall design is in [architecture.md](architecture.md).

## D1. Chosen code instead of sampling

**Choice:** measure only the code that the developer gives to a module.

**Why:** it gives exact times, counts and lock waits, with names that make sense in the engine. A sampling profiler interrupts the program periodically and cannot say how long one specific call took.

**Cost:** other code is invisible. Use `perf` to find an unknown hot spot, then add a module to study it.

## D2. One buffer per thread

**Choice:** a single-producer, single-consumer ring buffer for each thread.

| Alternative | Problem |
| --- | --- |
| Shared buffer with a mutex | Threads wait for each other, so the profiler creates the contention it should measure |
| Shared lock-free queue | All threads still modify the same cache line |

**Cost:** 1 MiB for each recording thread.

## D3. Drop records when the buffer is full

**Choice:** drop the new record and count it.

| Alternative | Problem |
| --- | --- |
| Wait for space | Adds pauses that look like real stalls |
| Grow the buffer | Allocates at the busiest moment, without a limit |
| Overwrite old records | The writer could change a record while the collector reads it |

**Cost:** results can be incomplete, which the report states.

## D4. Each binary caches its own recorder pointer

**Choice:** headers contain an `inline constinit thread_local` pointer. When it is null, an exported function returns the thread's recorder.

**Why:** Windows cannot export `thread_local` variables from a DLL. Other variables need `__declspec(dllimport)`, which `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS` does not add. Functions work everywhere. With one pointer per executable or DLL, all of them point to the same recorder, and no variable crosses the boundary. For the same reason, the `Enabled` flag is in the recorder and not in a global variable.

**Cost:** one library call per thread and binary.

## D5. `BenchmarkManager` is a singleton, not a service

**Choice:** keep `BenchmarkManager::Get()` from the existing stub.

**Why:** `ServiceLocator::Get` locks a mutex and throws if the service is missing. That is too slow for this use, and the benchmark must also work before services exist.

**Cost:** global state. It is limited, because recording happens only between `Start` and `Stop`.

## D6. Time stamp counter instead of `steady_clock`

**Choice:** read the CPU counter directly.

**Why:** 8.7 ns instead of 21 ns in our measurement, and every scope reads the clock twice.

**Cost:** code for each architecture, a calibration, and a check that the counter is invariant.

## D7. The manager creates and owns the modules

**Choice:** the `Create` functions return a reference to a module that lives until the program ends. Records store the address of its `ModuleInfo`.

| Alternative | Problem |
| --- | --- |
| Macros that create hidden static objects | The manager is no longer the one place that controls measuring, and names must be literals |
| The caller owns the module | Records may still point to it after it is destroyed |
| `std::shared_ptr` | Copying it changes an atomic counter that all threads share |

**Cost:** modules are never freed. They are small, and their number is limited by the names in the code. Do not create names at run time without a limit.

## D8. Record first, analyze later

**Choice:** write binary records while running and create all reports after stopping.

**Why:** formatting JSON while running would use much more CPU time and disk bandwidth than copying 32 bytes. The analyzer also becomes a function from records to results, which is easy to test.

**Cost:** no live results, and the capture file grows by 32 MB for each million records.

## D9. `ScopeMeasurement` deletes its copy operations itself

**Choice:** `ScopeMeasurement` and `MeasuredLock` do not inherit from `NonCopyable`.

**Why:** `NonCopyable` no longer has a virtual destructor, so inheriting would be free. But these types appear in the public API for a moment only, and four visible lines are clearer than a base class. `BenchmarkManager` keeps using `NonCopyable`.

**Cost:** a few repeated lines.

## D10. Measure the locking, not the mutex

**Choice:** `MutexBenchmark::Lock(mutex)` locks a normal mutex and returns a lock object that measures it.

| Alternative | Problem |
| --- | --- |
| A `ProfiledMutex` type | The type of the member changes, and `std::condition_variable` no longer accepts it |
| Replacing `pthread_mutex_lock` | Depends on the platform, has no names, and also catches the locks of other libraries |

**Cost:** each place that locks the mutex must be changed. Places that are not changed are not measured.

## D11. Switched at run time, not at compile time

**Choice:** the benchmark is off until `Start` is called. There is no CMake option and no macro.

**Why:** users link to a Utils library that is already built, so an option in its CMake files would not reach their code. One program can also contain binaries that were compiled with different settings. A run-time switch works for all of them, and can turn measuring on for a release build without compiling it again.

**Cost:** under 1 ns for each scope while it is off, and nothing measurable for a lock. Optional macros that remove even this can be added later on top of the modules.

## D12. The collector chooses its own interval

**Choice:** it sleeps 10 ms, or 1 ms when a buffer was more than a quarter full. There is no setting for it.

| Alternative | Problem |
| --- | --- |
| A `CollectInterval` setting | Users would need to know how the buffers work to choose a good value |
| The application thread wakes the collector when its buffer is half full | The system call runs inside the code that is being measured |
| No collector, write everything at `Stop` | The buffer must hold the whole session, and a crash loses all data |

**Cost:** up to 100 short wake-ups per second while little is recorded.

## D13. `Runner` uses long samples instead of fences

**Choice:** `Runner` repeats the code until one sample takes at least 1 ms, measures it with `steady_clock`, and reports the median and the median absolute deviation of 30 samples. The first call is discarded before the number of repetitions is chosen.

| Alternative | Problem |
| --- | --- |
| `lfence` around `rdtsc` for each call | Doubles the cost of the clock, from 8.7 to 17 ns, and is specific to x86 |
| Mean and standard deviation | Noise mostly adds time, so a few interrupted samples move them a lot |
| Choose the repetitions from the first call | The first call can allocate or load code; a 32 MB buffer made it take over 1 ms, and the runner measured single calls |

**Cost:** a run takes at least about 35 ms, and very short code is measured together with the loop around it.

## D14. CPU time is a separate module type

**Choice:** `CreateCpuScope` returns a `CpuScopeBenchmark`, a second instance of the same class template as `ScopeBenchmark`, instead of an option of `CreateScope`.

**Why:** with a run-time option, every scope checked it, stored 40 bytes for the start values, and called the CPU time code. That made the measuring code too large to inline, and a scope without a session went from 0.45 ns to about 2 ns. As a template parameter, `if constexpr` removes the code and `[[no_unique_address]]` removes the storage from normal scopes.

**Cost:** a second `Create` function, and a module can't switch between the two.

## D15. Keep the common path small enough to inline

**Choice:** code that runs only while recording, or only for CPU scopes, is in separate functions that are not inlined: `UTILS_NOINLINE` in a header, or a function in the library. `MeasuredLock` calls the mutex directly, not through `std::unique_lock`.

**Why:** the compiler inlines a function only below a cost limit (225 in Clang, here). Above it, the disabled path becomes a call with a stack frame: about 2 ns for a scope or a lock, which is several times the cost of the check itself. `std::unique_lock::lock` checks for errors that can't happen inside `MeasuredLock`, and those checks alone pushed it over the limit.

**Cost:** the structure follows the compiler, so a change can break it silently. Check the generated code, or the cost from a separate program, after changes to these types.

## D16. No hardware counters yet

**Choice:** cache misses, branch misses and instructions are not measured.

**Why:** on Linux they need `perf_event_open` with one file descriptor per thread and counter, and Windows has no comparable interface for normal programs. The only test machine is a virtual machine without a virtual PMU, where `perf_event_open` fails, so the code could not be verified at all.

**Cost:** a scope that is slow on the CPU shows high self time but not why. `perf stat`, `perf record` or VTune answer that without changes to the program.
