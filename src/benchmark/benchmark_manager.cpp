#include "utils/benchmark/benchmark_manager.hpp"
#include "utils/benchmark/analysis.hpp"
#include "utils/benchmark/capture.hpp"
#include "utils/benchmark/recorder_registry.hpp"
#include "utils/benchmark/reports.hpp"
#include "utils/threading/thread_name.hpp"
#include "utils/threading/thread_usage.hpp"

#include <algorithm>
#include <condition_variable>
#include <functional>
#include <span>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Utils::Benchmark
{
    struct BenchmarkManager::Session
    {
        BenchmarkSettings Settings;
        std::vector<std::shared_ptr<ICaptureSink>> Sinks;
        std::shared_ptr<CaptureFileSink> File;
        Time::ClockSample Begin;
        std::unordered_map<const ThreadRecorder*, uint32_t> ThreadIndices;
        std::vector<Record> Filtered;
        std::vector<ThreadInfo> Threads;
        std::jthread Collector;
        bool SinkFailed = false;
        bool Stopping = false;

        uint32_t GetThreadIndex(const ThreadRecorder& recorder)
        {
            const auto next = static_cast<uint32_t>(ThreadIndices.size());
            return ThreadIndices.try_emplace(&recorder, next).first->second;
        }

        void Call(const std::function<void(ICaptureSink&)>& function) noexcept
        {
            for (const auto& sink : Sinks) {
                try {
                    function(*sink);
                } catch (...) {
                    SinkFailed = true;
                }
            }
        }
    };

    namespace
    {
        double MeasureCost()
        {
            constexpr std::size_t Batch = 1000;
            constexpr std::size_t Rounds = 7;

            ThreadRecorder recorder({ .Capacity = Batch });
            const ModuleInfo module;
            std::vector<double> costs;

            for (std::size_t round = 0; round < Rounds; ++round) {
                recorder.Discard();
                const auto begin = Time::SteadyClock::now();

                for (std::size_t i = 0; i < Batch; ++i) {
                    const auto depth = recorder.EnterScope();
                    const uint64_t start = Time::TickClock::Now();
                    const uint64_t end = Time::TickClock::Now();
                    recorder.LeaveScope();
                    recorder.Push({ .Start = start,
                                    .End = end,
                                    .Module = &module,
                                    .Depth = depth });
                }

                const std::chrono::duration<double, std::nano> time =
                    Time::SteadyClock::now() - begin;
                costs.push_back(time.count() / static_cast<double>(Batch));
            }

            std::ranges::sort(costs);
            return costs[Rounds / 2];
        }

        double MeasureCpuCost()
        {
            constexpr std::size_t Batch = 50;
            constexpr std::size_t Rounds = 5;
            std::vector<double> costs;

            for (std::size_t round = 0; round < Rounds; ++round) {
                const auto begin = Time::SteadyClock::now();
                for (std::size_t i = 0; i < Batch; ++i) {
                    [[maybe_unused]] const auto start =
                        Threading::GetCurrentThreadUsage();
                    [[maybe_unused]] const auto end =
                        Threading::GetCurrentThreadUsage();
                }

                const std::chrono::duration<double, std::nano> time =
                    Time::SteadyClock::now() - begin;
                costs.push_back(time.count() / static_cast<double>(Batch));
            }

            std::ranges::sort(costs);
            return costs[Rounds / 2];
        }

        bool WriteFile(const std::filesystem::path& path,
                       const std::function<void(std::ostream&)>& write)
        {
            std::ofstream file(path, std::ios::trunc);
            if (!file)
                return false;

            write(file);
            file.close();
            return !file.fail();
        }
    } // namespace

    BenchmarkManager::BenchmarkManager() = default;
    BenchmarkManager::~BenchmarkManager() = default;

    BenchmarkManager& BenchmarkManager::Get()
    {
        static auto& manager = *new BenchmarkManager();
        return manager;
    }

    std::expected<void, EBenchmarkError>
    BenchmarkManager::Start(const BenchmarkSettings& settings)
    {
        const std::scoped_lock<std::mutex> lock(m_sessionMutex);

        if (m_session)
            return std::unexpected(EBenchmarkError::AlreadyRunning);

        if ((settings.OutputDirectory.empty() && !settings.Sink) ||
            settings.RecordsPerThread == 0 ||
            settings.RecordsPerThread > MaxRecordsPerThread)
            return std::unexpected(EBenchmarkError::InvalidSettings);

        auto session = std::make_unique<Session>();
        session->Settings = settings;

        if (!settings.OutputDirectory.empty()) {
            std::error_code error;
            std::filesystem::create_directories(settings.OutputDirectory,
                                                error);
            if (error)
                return std::unexpected(EBenchmarkError::CannotCreateOutput);

            session->File = std::make_shared<CaptureFileSink>(
                settings.OutputDirectory / CaptureFileName);
            if (!session->File->IsOpen() || session->File->HasFailed())
                return std::unexpected(EBenchmarkError::CannotCreateOutput);

            session->Sinks.push_back(session->File);
        }

        if (settings.Sink)
            session->Sinks.push_back(settings.Sink);

        auto& registry = RecorderRegistry::Get();
        registry.SetCapacity(settings.RecordsPerThread);
        registry.ForEach([](ThreadRecorder& recorder) {
            recorder.Discard();
            recorder.ResetDroppedCount();
        });

        SessionInfo info {
            .MeasurementCostNs = MeasureCost(),
            .CpuMeasurementCostNs = MeasureCpuCost(),
            .InvariantClock = Time::TickClock::IsInvariant(),
            .HypervisorPresent = Time::TickClock::IsHypervisorPresent(),
#ifdef NDEBUG
            .OptimizedLibrary = true,
#else
            .OptimizedLibrary = false,
#endif
        };
        info.Start = Time::ClockSample::Take();
        session->Begin = info.Start;
        session->Call([&](ICaptureSink& sink) { sink.Begin(info); });

        session->Collector = std::jthread(
            [this](const std::stop_token& token) { runCollector(token); });

        m_session = std::move(session);
        registry.SetCollecting(true);
        registry.SetEnabled(true);
        m_running.store(true, std::memory_order_relaxed);
        return {};
    }

    std::expected<void, EBenchmarkError> BenchmarkManager::Stop()
    {
        std::jthread collector;
        {
            const std::scoped_lock<std::mutex> lock(m_sessionMutex);
            if (!m_session || m_session->Stopping)
                return std::unexpected(EBenchmarkError::NotRunning);

            m_session->Stopping = true;
            m_running.store(false, std::memory_order_relaxed);
            collector = std::move(m_session->Collector);
        }

        collector.request_stop();
        if (collector.joinable())
            collector.join();

        const std::scoped_lock<std::mutex> lock(m_sessionMutex);

        auto& registry = RecorderRegistry::Get();
        registry.SetEnabled(false);
        collect();

        collectThreads(*m_session);
        registry.SetCollecting(false);

        const auto session = std::move(m_session);
        return finish(*session);
    }

    std::expected<void, EBenchmarkError>
    BenchmarkManager::finish(Session& session)
    {
        bool failed = false;

        try {
            const auto end = Time::ClockSample::Take();
            const auto& threads = session.Threads;
            session.Call([&](ICaptureSink& sink) { sink.End(end, threads); });

            failed = session.SinkFailed;
            writeReports(session, failed);
        } catch (...) {
            failed = true;
        }

        if (failed)
            return std::unexpected(EBenchmarkError::WriteFailed);
        return {};
    }

    void BenchmarkManager::collectThreads(Session& session) noexcept
    {
        try {
            auto& registry = RecorderRegistry::Get();
            auto& threads = session.Threads;

            registry.ForEach([&](ThreadRecorder& recorder) {
                const uint64_t dropped = recorder.GetDroppedCount();
                const bool used = session.ThreadIndices.contains(&recorder);

                if (!used && dropped == 0)
                    return;

                threads.push_back({ .Index = session.GetThreadIndex(recorder),
                                    .Id = recorder.GetThreadId(),
                                    .Name = registry.GetThreadName(recorder),
                                    .DroppedRecords = dropped });
            });

            std::ranges::sort(threads, {}, &ThreadInfo::Index);
        } catch (...) {
            session.SinkFailed = true;
        }
    }

    void BenchmarkManager::writeReports(const Session& session, bool& failed)
    {
        const auto& directory = session.Settings.OutputDirectory;
        const auto reports = session.Settings.Reports;

        if (session.File && !failed &&
            (reports.Summary || reports.Csv || reports.Trace)) {
            const auto capture = LoadCapture(directory / CaptureFileName);
            if (capture) {
                const auto analysis = Analyze(*capture);
                const auto write = [&](bool wanted, std::string_view name,
                                       auto writer) {
                    if (wanted)
                        failed = !WriteFile(
                                     directory / name,
                                     [&](std::ostream& out) { writer(out); }) ||
                                 failed;
                };

                write(reports.Summary, SummaryFileName, [&](auto& out) {
                    WriteSummary(out, *capture, analysis);
                });
                write(reports.Csv, CsvFileName,
                      [&](auto& out) { WriteCsv(out, *capture, analysis); });
                write(reports.Trace, TraceFileName,
                      [&](auto& out) { WriteTrace(out, *capture); });
            } else {
                failed = true;
            }
        }
    }

    void BenchmarkManager::Collect()
    {
        const std::scoped_lock<std::mutex> lock(m_sessionMutex);

        if (m_session)
            collect();
    }

    double BenchmarkManager::collect() noexcept
    {
        auto& session = *m_session;
        double fullest = 0.0;

        try {
            fullest = collectRecords(session);
        } catch (...) {
            session.SinkFailed = true;
        }
        return fullest;
    }

    double BenchmarkManager::collectRecords(Session& session)
    {
        double fullest = 0.0;

        const auto isUsage = [](const Record& record) {
            return record.Kind == ERecordKind::CpuTime ||
                   record.Kind == ERecordKind::ContextSwitches;
        };

        const auto isOld = [&](const Record& record) {
            return record.Start < session.Begin.Ticks && !isUsage(record);
        };

        RecorderRegistry::Get().ForEach([&](ThreadRecorder& recorder) {
            const std::size_t capacity = recorder.GetBufferCapacity();

            const std::size_t count =
                recorder.Collect([&](std::span<const Record> records) {
                    if (std::ranges::any_of(records, isOld)) {
                        auto& kept = session.Filtered;
                        kept.clear();
                        for (const auto& record : records) {
                            if (!isOld(record)) {
                                kept.push_back(record);
                                continue;
                            }
                            // The usage of a scope is pushed just before it.
                            while (record.Kind == ERecordKind::Scope &&
                                   !kept.empty() && isUsage(kept.back()) &&
                                   kept.back().Module == record.Module &&
                                   kept.back().Depth == record.Depth)
                                kept.pop_back();
                        }
                        records = kept;
                    }

                    if (records.empty())
                        return;

                    const auto index = session.GetThreadIndex(recorder);
                    session.Call([&](ICaptureSink& sink) {
                        sink.Write(index, records);
                    });
                });

            if (capacity != 0)
                fullest = std::max(fullest, static_cast<double>(count) /
                                                static_cast<double>(capacity));
        });

        return fullest;
    }

    void BenchmarkManager::runCollector(const std::stop_token& token)
    {
        Threading::SetCurrentThreadName("Benchmark");

        std::mutex mutex;
        std::condition_variable_any wake;
        auto sleep = Detail::GetCollectorSleep(0.0);

        while (true) {
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait_for(lock, token, sleep, [] { return false; });
            }
            if (token.stop_requested())
                return;

            const std::scoped_lock<std::mutex> lock(m_sessionMutex);
            if (!m_session)
                return;
            sleep = Detail::GetCollectorSleep(collect());
        }
    }

    bool BenchmarkManager::IsRunning() const noexcept
    {
        return m_running.load(std::memory_order_relaxed);
    }

    template <class Module, class... Args>
    Module& BenchmarkManager::getModule(
        std::map<std::string, std::unique_ptr<Module>, std::less<>>& modules,
        std::string_view name, Args&&... args)
    {
        const std::scoped_lock<std::mutex> lock(m_modulesMutex);

        auto it = modules.find(name);
        if (it == modules.end()) {
            it = modules
                     .emplace(std::string(name),
                              std::make_unique<Module>(
                                  ModuleKey {}, std::string(name),
                                  std::forward<Args>(args)...))
                     .first;
        }
        return *it->second;
    }

    ScopeBenchmark&
    BenchmarkManager::CreateScope(std::string_view name,
                                  const std::source_location& location)
    {
        return getModule(m_scopes, name, location);
    }

    CpuScopeBenchmark&
    BenchmarkManager::CreateCpuScope(std::string_view name,
                                     const std::source_location& location)
    {
        return getModule(m_cpuScopes, name, location);
    }

    MutexBenchmark&
    BenchmarkManager::CreateMutex(std::string_view name,
                                  const std::source_location& location)
    {
        return getModule(m_mutexes, name, location);
    }

    CounterBenchmark&
    BenchmarkManager::CreateCounter(std::string_view name,
                                    const std::source_location& location)
    {
        return getModule(m_counters, name, location);
    }

    FlowBenchmark&
    BenchmarkManager::CreateFlow(std::string_view name,
                                 const std::source_location& location)
    {
        return getModule(m_flows, name, location);
    }

    void BenchmarkManager::MarkFrame() noexcept
    {
        Detail::PushInstant(m_frame, ERecordKind::Frame, 0);
    }

    void BenchmarkManager::SetThreadName(std::string_view name)
    {
        const auto& recorder = ThreadRecorder::GetCurrent();

        if (recorder.IsClosed())
            return;

        RecorderRegistry::Get().SetThreadName(recorder, std::string(name));
        Threading::SetCurrentThreadName(name);
    }
} // namespace Utils::Benchmark
