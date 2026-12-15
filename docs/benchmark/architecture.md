# Benchmark Module Architecture

The benchmark is a tool for executables and libraries that link to Utils. `BenchmarkManager` is its center: it takes the settings, creates the objects that measure, and writes the results to files. Utils itself is not measured.

The objects that measure are called **modules** here:

| Module | Measures |
| --- | --- |
| `ScopeBenchmark` | A line, a block or a function |
| `CpuScopeBenchmark` | The same, and how much of the time the thread ran on a CPU |
| `MutexBenchmark` | Waiting for a mutex, and holding it |
| `FlowBenchmark` | The time from handing work over to starting it, often on another thread |
| `CounterBenchmark` | A value over time, for example the number of entities |

Frames are marked with `BenchmarkManager::MarkFrame()`, and `Runner` measures very short code outside of a session.

Every measurement also records the thread that made it. The caller does not have to pass it.

## 1. Requirements

| Requirement | Answer | Section |
| --- | --- | --- |
| Minimal impact | Each thread writes 32-byte records to its own buffer, without locks or system calls | 3, 4 |
| Multithreading | One buffer per thread, one collector that reads them all | 4 |
| Know which thread is measured | Detected automatically, with an optional name | 2, 4 |
| Output to a file | Binary capture while running, reports after stopping | 6 |
| Time of one code line or block | `ScopeBenchmark` | 2 |
| Time of a function and its callees | Nested scopes, with inclusive and self time | 2, 5 |
| Bottlenecks and stalls | Self time, blocked time, off-CPU time, percentiles | 5 |
| Mutex waits and thread interaction | `MutexBenchmark` records waits and holds, and the report links them | 5 |

**Added, because the results are hard to trust or use without them:** percentiles, frame marks, dropped-record counts, measurement of the benchmark's own cost, and a runner for micro-benchmarks.

**Not in scope:** measuring Utils itself, GPU timing, memory allocation tracking, live viewing over a network, and sampling of unmeasured code (use `perf` or VTune for that).

> A callee without its own module is not listed separately. Its time is part of the self time of the nearest measured caller.

## 2. Public API

All names are in `Utils::Benchmark`.

### Set up, start and stop

```cpp
#include "utils/benchmark/benchmark_manager.hpp"

using namespace Utils::Benchmark;

int main()
{
    auto& manager = BenchmarkManager::Get();

    const auto started = manager.Start({ .OutputDirectory = "results" });
    if (!started)
        return 1; // started.error() is an EBenchmarkError

    RunGame();

    const auto stopped = manager.Stop(); // writes the reports
}
```

| Setting | Default | Meaning |
| --- | --- | --- |
| `OutputDirectory` | none | Gets `capture.ubt` and the reports. Created if needed. Existing files are replaced |
| `Reports` | all | `{ .Summary, .Csv, .Trace }`, for example `.Reports = { .Trace = false }` |
| `Sink` | none | Also receives the records, see [Receiving the records](#receiving-the-records) |
| `RecordsPerThread` | 32,768 | Size of each thread's buffer. Increase it if a report says that records were dropped |

`IsRunning()` is false from the moment `Stop` begins, and never waits for it. `Start` needs `OutputDirectory`, `Sink` or both. It fails with `AlreadyRunning`, `InvalidSettings` or `CannotCreateOutput`. `Stop` fails with `NotRunning`, or with `WriteFailed` when a file or the sink failed; the session has ended anyway.

Nothing is recorded before `Start` or after `Stop`, so the benchmark is **off by default**. Measuring code can stay in the program: without a running session it costs under 1 ns for each scope.

### Measure a block, a line or a function

The manager creates a module once, and the code uses it as often as needed:

```cpp
ScopeBenchmark& physics = manager.CreateScope("Physics");

{
    const auto measurement = physics.Measure(); // a block: until the closing brace
    Simulate();
}

auto path = physics.Measure([&] { return FindPath(a, b); }); // one line
```

`CreateCpuScope` creates the same kind of module, which also reads the thread's CPU time and, on Linux, its context switches. That costs about 2 µs, so use it for scopes of 100 µs or more, to see whether they were slow because the thread didn't run:

```cpp
CpuScopeBenchmark& loading = manager.CreateCpuScope("LoadLevel");
loading.Measure([&] { LoadLevel(name); });
```

Inside a function, a `static` reference creates the module on the first call only:

```cpp
void World::Update()
{
    static auto& benchmark = BenchmarkManager::Get().CreateScope("World::Update");
    const auto measurement = benchmark.Measure(); // the whole function
    ...
}
```

### Measure a mutex

The mutex keeps its type. Only the code that locks it changes:

```cpp
std::mutex m_mutex;
MutexBenchmark& m_mutexBenchmark = manager.CreateMutex("Scene::m_mutex");

{
    auto lock = m_mutexBenchmark.Lock(m_mutex); // instead of std::scoped_lock
    m_objects.push_back(object);
}

auto lock = m_mutexBenchmark.Lock(m_mutex);
lock.Wait(m_condition, [&] { return m_ready; }); // a normal std::condition_variable
```

`LockShared(m_sharedMutex)` does the same for a `std::shared_mutex`. A lock that is free at once records no wait. Like `std::unique_lock`, the returned lock has `Lock()`, `Unlock()` and `OwnsLock()`, and throws `std::system_error` for `Lock()` while it owns the mutex or `Unlock()` while it doesn't.

Every place that locks the mutex should use the module. A direct `m_mutex.lock()` still works, but is missing from the results, so a wait that it causes has no known holder.

### Flows, counters and frames

```cpp
FlowBenchmark& tasks = manager.CreateFlow("Task");
CounterBenchmark& queueSize = manager.CreateCounter("Queue size");

// Producer
const uint32_t id = tasks.Send(); // 0 if no session is running
queue.Push({ id, work });
queueSize.Set(static_cast<double>(queue.Size()));

// Consumer, maybe on another thread
tasks.Receive(item.Id);

// Main loop
manager.MarkFrame(); // once per frame, on the thread that runs the frames
```

The summary shows how long tasks waited between `Send` and `Receive`, and the trace draws an arrow between the two. Counter values that are not finite numbers (NaN, infinity) are left out of the statistics and the trace. Frames get percentiles and a list of the slowest ones, with their start time, so they can be found on the timeline.

### Threads

```cpp
manager.SetThreadName("Render"); // optional, call it on the thread itself
```

Each thread is identified by its operating system id, and by the name if it has one. `SetThreadName` also gives the thread this name in the operating system, so debuggers show it too. A thread that already has a name there, for example from `Threading::SetCurrentThreadName` or another library, gets it without the call. On Linux, a thread that was never named has the name of the program. One module can be used by several threads at once. The report shows them separately. This is an example of the format, not a measurement:

```text
Module           Thread          Calls     Total      Mean       p99
World::Update    Main (4711)       600    4.8 s     8.0 ms   14.2 ms
Physics          Worker 1 (4713)   600    2.1 s     3.5 ms    6.0 ms
Physics          Worker 2 (4714)   600    2.2 s     3.7 ms    6.3 ms
```

### Rules

- Calling a `Create` function again with the same name returns the same module. These functions take a lock and search by name, so do not call them in a loop.
- Modules can be created before `Start`, on any thread. They belong to the manager and are never destroyed, so references stay valid.
- Use one `MutexBenchmark` for each mutex object. If two mutexes share one, the report can blame the wrong thread.
- A measurement must end on the thread where it began. Do not keep one open across a `co_await`.
- `RecordsPerThread` applies to threads that create their buffer during the session. A thread that already has one keeps its size, because only the thread itself may replace it.
- A measurement that started before `Start` is not recorded, also if it ends during the session.

### Receiving the records

A sink receives the records directly, for example to show them in the game or to send them to another tool:

```cpp
class MySink : public ICaptureSink
{
public:
    void Begin(const SessionInfo& session) override;
    void Write(uint32_t threadIndex, std::span<const Record> records) override;
    void End(const Time::ClockSample& end,
             std::span<const ThreadInfo> threads) override;
};

manager.Start({ .Sink = std::make_shared<MySink>() });
```

- `Write` receives the records of one thread, in the order the measurements ended. `End` lists the threads with their index, id, name and number of dropped records.
- Ticks become nanoseconds with `Time::TickConverter(session.Start, end)`. `SessionInfo` also has the cost of one measurement and the clock warnings.
- `MemoryCaptureSink` keeps everything in a `Capture`, the same structure that `LoadCapture` reads from a file. `Analyze(capture)` and the functions in `reports.hpp` work on both, so a capture can be analyzed again later.
- The functions are never called by two threads at once, but may be called on any thread. They must not call `BenchmarkManager`, which would deadlock.
- `Collect()` passes the waiting records to the sink immediately.

### Linking

An executable needs the headers and the library: `Utils.dll` with its import library `Utils.lib` on Windows, `libUtils.so` on Linux. No special compile options or definitions are needed.

- All binaries of a program must use the same shared Utils. Then they share one `BenchmarkManager`, and the results of an executable and its libraries are in the same report.
- The API uses standard library types, so the executable must use a compatible compiler and standard library. On Windows, it also needs the same configuration: Debug with Debug, Release with Release.

## 3. Structure

```mermaid
flowchart LR
    subgraph App["Application threads"]
        T1["Thread 1: uses modules"] --> R1["Recorder 1"]
        T2["Thread 2: uses modules"] --> R2["Recorder 2"]
    end
    subgraph Lib["Utils library"]
        C["Collector thread"]
        S[("capture.ubt")]
        A["Analyzer"]
    end
    R1 --> C
    R2 --> C
    C --> S
    S -->|after Stop| A
    A --> O1["summary.txt"]
    A --> O2["stats.csv"]
    A --> O3["trace.json"]
```

Work moves to the right, away from the application: threads only store records, the collector only copies them, and everything expensive happens after the measurement.

| Component | Responsibility | File (`include/utils/benchmark/`) |
| --- | --- | --- |
| `BenchmarkManager` | Settings, start and stop, creates modules, the collector thread | `benchmark_manager.hpp` |
| `ScopeBenchmark`, `CpuScopeBenchmark` | Modules for scopes, and the objects that measure one run (RAII) | `scope_benchmark.hpp` |
| `MutexBenchmark`, `MeasuredLock`, `MeasuredSharedLock` | Module for a mutex, and the locks it returns (RAII) | `mutex_benchmark.hpp` |
| `CounterBenchmark`, `FlowBenchmark` | Modules for values and for handovers | `event_benchmarks.hpp` |
| `ModuleKey` | Lets only the manager create modules | `module_key.hpp` |
| `ICaptureSink`, `SessionInfo`, `ThreadInfo` | Receives the records of a session | `capture_sink.hpp` |
| `Capture`, `CaptureFileSink`, `MemoryCaptureSink`, `LoadCapture` | A session as data, in a file or in memory | `capture.hpp` |
| `Histogram`, `Analyze` | Statistics, call tree, lock blockers, flows, frames | `analysis.hpp` |
| `WriteSummary`, `WriteCsv`, `WriteTrace` | The reports | `reports.hpp` |
| `Record`, `ModuleInfo` | Data formats | `record.hpp` |
| `ThreadRecorder` | Buffer of one thread | `thread_recorder.hpp` |
| `RecorderRegistry` | All recorders, switches them on and off | `recorder_registry.hpp` |
| `Runner`, `DoNotOptimize`, `ClobberMemory` | Micro-benchmarks | `runner.hpp` |

Sources go to `src/benchmark/`, tests to `tests/benchmark/`. CMake already finds both.

Parts that are useful without the benchmark are general Utils components:

| Component | Responsibility | File (`include/utils/`) |
| --- | --- | --- |
| `Time::TickClock`, `Time::TickConverter` | Reads CPU ticks and converts them to nanoseconds | `time/tick_clock.hpp` |
| `Threading::SpscRingBuffer` | Queue without locks between two threads | `threading/spsc_ring_buffer.hpp` |
| `Threading::GetCurrentThreadId` | Thread id of the operating system | `threading/thread_id.hpp` |
| `Threading::SetCurrentThreadName`, `GetCurrentThreadName` | Thread name that debuggers show | `threading/thread_name.hpp` |
| `Threading::GetCurrentThreadCpuTime`, `GetCurrentThreadSwitches` | CPU time and context switches of the calling thread | `threading/thread_usage.hpp` |
| `UTILS_NOINLINE` | Keeps a rare path out of the caller, so the common path can be inlined | `compiler.hpp` |

### Data formats

```cpp
struct ModuleInfo // one for each module, owned by the manager
{
    std::string Name;
    std::source_location Location; // where the module was created
    EModuleKind Kind;              // Scope, Mutex, Counter, Flow or Frame
    bool MeasureCpuTime;           // a CpuScopeBenchmark
};

struct Record
{
    uint64_t Start;       // ticks
    uint64_t End;         // ticks; the bits of a double for counters
    const ModuleInfo* Module;
    uint32_t Id;          // links a task's creation to its execution
    uint16_t Depth;       // nesting level of the scope
    ERecordKind Kind;     // see below
    uint8_t Reserved;     // would be uninitialized padding otherwise
};
static_assert(sizeof(Record) == 32); // two per cache line
static_assert(std::is_trivially_copyable_v<Record>);
```

| Kind | Start | End |
| --- | --- | --- |
| `Scope`, `LockWait`, `SharedLockWait`, `ConditionWait`, `LockHold`, `SharedLockHold` | ticks | ticks |
| `CpuTime` | thread CPU time at the start, ns | the same at the end |
| `ContextSwitches` | voluntary switches during the scope | involuntary switches |
| `Counter` | ticks | the bits of the `double` value |
| `Frame`, `FlowSend`, `FlowReceive` | ticks | the same ticks |

`CpuTime` and `ContextSwitches` are written right before the `Scope` record they belong to. Flows put their id in `Id`.

The thread is not in the record, because every buffer belongs to one thread. The sink gets each thread's id and name once, in `End`.

A scope creates **one record when it ends**, not separate begin and end records. This halves the data, and a dropped record can never leave a begin without its end.

## 4. Recording

### One recorder per thread

A `ThreadRecorder` is a ring buffer with one writer (its thread) and one reader (the collector).

```mermaid
sequenceDiagram
    participant T as Application thread
    participant R as Ring buffer
    participant C as Collector
    T->>R: write the record into slot Head
    T->>R: Head = Head + 1 (release)
    C->>R: read Head (acquire)
    C->>R: copy the records from Tail to Head
    C->>R: Tail = Head (release)
```

- The release and acquire pair guarantees that the collector sees a complete record.
- `Head`, `Tail` and the `Enabled` flag are on separate cache lines. Otherwise each collector write would slow down the application threads (false sharing).
- The writer compares `Head` with its own copy of the limit, and reads the real `Tail` only when they are equal. This way it rarely touches a cache line that the collector changes.
- The buffer is created by the thread's first record, so threads that never record need only 128 bytes.

**When the buffer is full, the new record is dropped and counted.** The application never waits for the profiler. Reports show the count, and warn that results are incomplete if it is not zero.

By default a buffer holds 32,768 records, which is 1 MiB for each thread.

### When the collector runs

The collector empties the buffers, then sleeps, and repeats. It chooses the sleep time itself from the fullest buffer it found:

```cpp
// fullestBuffer: how full the fullest buffer was, from 0.0 to 1.0
constexpr std::chrono::milliseconds GetCollectorSleep(double fullestBuffer) noexcept
{
    return std::chrono::milliseconds { fullestBuffer > 0.25 ? 1 : 10 };
}
```

Normally it wakes about 100 times per second and only copies a few records. If a thread starts to record a lot, it wakes more often. `Stop` wakes it immediately.

With a sleep of 10 ms, a thread can record about 3 million records per second before its buffer is full. A sudden burst can still fill a buffer during one sleep: those records are dropped and counted, and a larger `RecordsPerThread` helps. Windows may sleep longer than requested, often about 16 ms, which lowers the limit to about 2 million.

### Lifetimes

| Situation | Behavior |
| --- | --- |
| First record on a thread | The library creates and registers the recorder, with the id of the thread |
| Thread exits while recording | A `thread_local` object in the library closes the recorder. The collector reads the rest and frees the buffer |
| Thread exits while not recording | Nothing would collect again, so the buffer is freed at once. Records still in it are counted as dropped |
| Record made after that, in another `thread_local` destructor | Dropped. The small recorder object is never freed, so cached pointers stay valid |
| Scope still open at `Stop` | Not in the report. If its record arrives later, the next session ignores it because it started too early |
| Program exit | `BenchmarkManager` is never destroyed, so late calls are safe |
| `Stop` was not called | There are no reports, but the capture file has the collected records and can be analyzed later |

The collector is stopped by `Stop`, never by a static destructor: on Windows, joining a thread while a DLL unloads can deadlock.

### Clock

On x86-64 the clock is the CPU's time stamp counter (TSC), on ARM64 it is `cntvct_el0`. Ticks are converted after the measurement, with a factor found by comparing the counter to `steady_clock` at start and stop.

`TickClock::IsInvariant` tells whether the CPU promises a constant rate in all power states (invariant TSC). If not, `Start` still works and the summary shows a warning: practically all current CPUs have it, but virtual machines often hide it. Other architectures use `steady_clock`.

Scopes read the TSC without a fence, so the CPU may move nearby instructions across the reading. This is irrelevant for a microsecond, but not for ten nanoseconds. `Runner` avoids the problem for such short code: it repeats the code until a sample takes at least 1 ms, so a few nanoseconds at either end don't matter.

### Measured cost

Measured from a separate program that links the release `libUtils.so`, with `Runner`. Clang 24, `-O2`, Ryzen 5 5600 in VirtualBox. Other machines will differ, and results in this virtual machine vary by about 2 ns between runs.

| Operation | No session | Recording |
| --- | --- | --- |
| Scope (`Measure()` or `Measure(function)`) | 0.4 to 0.5 ns | 17 to 20 ns |
| CPU scope | 2 ns | 1.8 to 2.3 µs |
| `MutexBenchmark::Lock` and unlock, uncontended | 5.9 to 7.6 ns | 18 to 23 ns |
| `std::mutex` lock and unlock, for comparison | 5.7 to 7.6 ns | |
| `CounterBenchmark::Set` | 0.4 ns | 9 to 10 ns |

Two clock readings make up almost all the cost of a scope. Without a session, a scope is one load of a `thread_local` pointer and one branch, and a lock is the plain mutex. That only holds while the compiler inlines the measuring code, so the rare paths (CPU time, a recording lock) live in separate functions.

**Budget for a scope:** under 1 ns without a session and under 25 ns while recording, on this machine. Code shorter than about 1 µs should not get its own scope. `Start` measures the cost of an empty scope and, separately, what reading the CPU time adds to a CPU scope. The summary shows the estimated total and its share of the measured time, with a warning above 5%. The numbers are not corrected automatically, because a wrong correction is harder to notice than a visible overhead.

## 5. Analysis

### Inclusive and self time

- **Inclusive time**: from start to end of a scope.
- **Self time**: inclusive time without measured callees and waits. This is where optimizing helps.

A thread's records are ordered by end time, so a callee is always stored before its caller. The analyzer reads them **backwards**: callers come first, and a stack of open callers gives the parent of each record.

```text
for each record, last to first:
    while the stack is not empty and
          (top.Start > record.Start or top.Depth >= record.Depth): pop
    parent = top of the stack, if any
    parent.Self -= record.Duration
    push record
```

This takes linear time, and the stack is never deeper than the nesting. Lock holds are excluded because they can overlap scopes.

It was tested against known call trees of about 290,000 scopes. All parents were correct with no drops, even with many equal timestamps. With 20% of records dropped *and* a very coarse clock, 0.3% of parents were wrong. Self times matched in every case.

### Locks

| Record | Meaning |
| --- | --- |
| `LockWait`, `SharedLockWait` | From a failed `try_lock` until the lock is acquired. Uncontended locks create none |
| `LockHold`, `SharedLockHold` | From acquiring to releasing |
| `ConditionWait` | Waiting for a condition variable |

`ConditionWait` is separate because a worker waiting for a task is idle, not blocked by a bottleneck.

For every wait, the analyzer looks for the hold of the same module on another thread that ended last before the wait ended, and not before it started: that thread released the mutex, so the waiting thread could take it. It searches back over at most 64 holds. Then it finds the innermost scope of the holding thread that was open when the hold started. The report can then name the cause: *"Render (4712) waited 4.10 ms in 12 waits for Scene::m_mutex, held by Physics (4713) in RebuildTree"*. Each mutex lists its five largest causes.

Waits inside a scope count as its **blocked** time (lock waits) or **waiting** time (condition waits), not as self time.

Implementation rules for `MeasuredLock`:

1. The hold record is written **after** unlocking, so the mutex is not held longer than needed.
2. The start of the hold is stored in the lock object, not in the module. Several readers of a `std::shared_mutex` can then be measured at the same time.
3. While a thread waits for a condition variable the mutex is free, so `Wait` ends the hold before and starts a new one after.

### Stalls

| Kind | Source | Availability |
| --- | --- | --- |
| Blocked on a known lock or condition | Lock records | Always, exact |
| Off the CPU for another reason (I/O, preemption, sleep) | Wall time minus thread CPU time, and context switches | Opt-in with `CreateCpuScope`, for scopes over 100 µs because of its cost. Switches on Linux only |
| On the CPU but slow (cache or branch misses) | Hardware counters | Not implemented. Use `perf stat` or VTune |

Values that the system can't provide are shown as "-", never as zero. Reading the CPU time is a system call, and about half of it falls inside the scope, about 1 to 2 µs here. So a fully busy scope can read slightly more CPU time than wall time; the analysis limits each call's CPU time to its wall time. On Windows the CPU time only advances about every 15 ms.

### Statistics

Each module gets, for each thread and in total: count, total, self, blocked, waiting, minimum, mean, maximum, p50, p95 and p99. Percentiles matter because a mean of 2 ms can hide a 40 ms stutter. They come from a histogram with logarithmic buckets: each power of two is split into 32 buckets, so a percentile is off by at most about 1.6%. Values below 64 ns are exact.

The call tree merges calls by their path from the top: `Update > Physics` and `Render > Physics` are separate nodes.

## 6. Output

| File | Content | For |
| --- | --- | --- |
| `capture.ubt` | All records, binary | Written while running. Can be analyzed again, also after a crash |
| `summary.txt` | Warnings, session, threads, top self times, CPU time, call tree, locks and who blocked whom, flows, counters, slowest frames | Reading first |
| `stats.csv` | One row per scope module and thread, plus one with thread `all` | Comparing runs |
| `trace.json` | Chrome trace format | Timeline in [Perfetto](https://ui.perfetto.dev) |

The summary warns when records were dropped, the session didn't end with `Stop`, the clock isn't invariant, a virtual machine was detected, Utils was built without optimizations, or measuring took more than 5% of the measured time.

In the trace, every thread has a track for its scopes and waits, one for its mutex holds (holds can overlap scopes, which one track can't show), and one for its frames. Counters become graphs, and flows arrows.

The capture file starts with the magic `UTBENCH`, a format version and a byte-order mark, followed by blocks with a type and a size: the session, a module the first time it appears, records of one thread, a clock sample every 100 ms, and the end with the thread list. A truncated file is read up to the last complete block, and the last clock sample is used as the end. The file is flushed with every clock sample, so a crash of the program loses at most the last 100 ms. It uses the byte order of the machine that wrote it, and a reader rejects other byte orders and newer versions. Damaged indexes stop the reading instead of allocating memory. The current format version is 2.

If writing fails, for example because the disk is full, the rest of the data is discarded, the buffers are still emptied, and `Stop` returns `WriteFailed`. An exception from a user sink, or a failed allocation while collecting or writing the reports, is caught the same way: the collector thread keeps running, and the session always ends.

## 7. Testing

| What | How |
| --- | --- |
| Analyzer, histogram, reports | Hand-written captures where one tick is one nanosecond, with exact expected results. No clocks or threads |
| Capture file | Round trip, a file cut in the middle of a block, other files, newer versions, damaged indexes |
| Recorder | Full, wrap-around and drop behavior, with a manual collector |
| Concurrency | Several writers with a collector, with the `tsan` preset. Every record is either collected or counted as dropped |
| Memory | Buffers are freed when their thread exits. Tested directly, because LeakSanitizer only finds memory that is no longer reachable |
| Locks, flows, frames, CPU time | Real threads synchronized with `std::latch` or sleeps. Checks that a wait exists and names the right holder, with generous time limits |
| Collector | A thread records four times its buffer size in bursts. Nothing may be dropped |
| Modules | Same name gives the same module, `Measure` keeps the return type of its function, results are separate for each thread |
| Cost | A separate program in an optimized build, as in [Measured cost](#measured-cost). Not part of CI, where timing is unreliable |

Tests never compare real durations to exact values. Mutation tests confirmed that the tests fail when the self time, the parent search, the holder's scope, the capture index checks, the collector or the condition-wait kind is broken.

## 8. Build changes

None for users of the library. CMake already finds the new sources and tests.

Measure your own program in an optimized build, never in Debug.

## 9. Roadmap

Each phase ends with working, tested code.

| Phase | Result |
| --- | --- |
| 1. Foundation (done) | `TickClock`, `SpscRingBuffer`, `Record`, `ThreadRecorder` with thread ids |
| 2. Manager and scopes (done) | `BenchmarkManager` with settings, `ScopeBenchmark`, manual collection |
| 3. Output (done) | Collector thread, capture file, analyzer, summary, CSV, Perfetto trace |
| 4. Threads (done) | `MutexBenchmark`, wait-to-holder links, `FlowBenchmark` for a task's creation and execution |
| 5. Precision (done) | `CounterBenchmark`, frames, `Runner`, CPU time. Hardware counters are not done |

## 10. Risks

| Risk | Response |
| --- | --- |
| Windows behaves differently for `thread_local` in DLLs | The design shares no `thread_local` or variable between binaries. So far it ran on Linux only, so CI must confirm this |
| Too many scopes distort the results | Overhead estimate for each module in the summary |
| The collector competes for a CPU core | It sleeps most of the time, and only copies when it wakes |
| Virtual machines hide the time that the host takes | The summary shows whether a hypervisor was detected |
| An exception inside a sink or a full disk | Caught; `Stop` returns `WriteFailed` and the session still ends |
