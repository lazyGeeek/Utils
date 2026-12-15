#pragma once

#include "utils/benchmark/capture_sink.hpp"
#include "utils/benchmark/event_benchmarks.hpp"
#include "utils/benchmark/mutex_benchmark.hpp"
#include "utils/benchmark/record.hpp"
#include "utils/benchmark/scope_benchmark.hpp"
#include "utils/non_copyable.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <source_location>
#include <stop_token>
#include <string>
#include <string_view>

namespace Utils::Benchmark
{
    enum class EBenchmarkError : uint8_t
    {
        AlreadyRunning,
        NotRunning,
        InvalidSettings,
        CannotCreateOutput,
        WriteFailed,
    };

    struct ReportSettings
    {
        bool Summary = true;
        bool Csv = true;
        bool Trace = true;
    };

    struct BenchmarkSettings
    {
        std::filesystem::path OutputDirectory {};
        ReportSettings Reports {};
        std::shared_ptr<ICaptureSink> Sink {};
        std::size_t RecordsPerThread = 32'768;
    };

    namespace Detail

    {
        [[nodiscard]] constexpr std::chrono::milliseconds
        GetCollectorSleep(double fullestBuffer) noexcept
        {
            constexpr double Busy = 0.25;
            return std::chrono::milliseconds { fullestBuffer > Busy ? 1 : 10 };
        }
    } // namespace Detail

    class BenchmarkManager : public NonCopyable
    {
    public:
        static constexpr std::size_t MaxRecordsPerThread = 16'777'216;
        static constexpr std::string_view CaptureFileName = "capture.ubt";
        static constexpr std::string_view SummaryFileName = "summary.txt";
        static constexpr std::string_view CsvFileName = "stats.csv";
        static constexpr std::string_view TraceFileName = "trace.json";

        static BenchmarkManager& Get();

        std::expected<void, EBenchmarkError>
        Start(const BenchmarkSettings& settings);

        std::expected<void, EBenchmarkError> Stop();

        void Collect();

        [[nodiscard]] bool IsRunning() const noexcept;

        ScopeBenchmark& CreateScope(std::string_view name,
                                    const std::source_location& location =
                                        std::source_location::current());
        CpuScopeBenchmark& CreateCpuScope(std::string_view name,
                                          const std::source_location& location =
                                              std::source_location::current());
        MutexBenchmark& CreateMutex(std::string_view name,
                                    const std::source_location& location =
                                        std::source_location::current());
        CounterBenchmark& CreateCounter(std::string_view name,
                                        const std::source_location& location =
                                            std::source_location::current());
        FlowBenchmark& CreateFlow(std::string_view name,
                                  const std::source_location& location =
                                      std::source_location::current());

        void MarkFrame() noexcept;

        void SetThreadName(std::string_view name);

    private:
        struct Session;

        BenchmarkManager();
        ~BenchmarkManager();

        double collect() noexcept;
        double collectRecords(Session& session);
        void collectThreads(Session& session) noexcept;
        void writeReports(const Session& session, bool& failed);
        void runCollector(const std::stop_token& token);
        std::expected<void, EBenchmarkError> finish(Session& session);

        template <class Module, class... Args>
        Module& getModule(std::map<std::string, std::unique_ptr<Module>,
                                   std::less<>>& modules,
                          std::string_view name, Args&&... args);

        mutable std::mutex m_sessionMutex;
        std::unique_ptr<Session> m_session;
        std::atomic<bool> m_running { false };

        std::mutex m_modulesMutex;
        std::map<std::string, std::unique_ptr<ScopeBenchmark>, std::less<>>
            m_scopes;
        std::map<std::string, std::unique_ptr<CpuScopeBenchmark>, std::less<>>
            m_cpuScopes;
        std::map<std::string, std::unique_ptr<MutexBenchmark>, std::less<>>
            m_mutexes;
        std::map<std::string, std::unique_ptr<CounterBenchmark>, std::less<>>
            m_counters;
        std::map<std::string, std::unique_ptr<FlowBenchmark>, std::less<>>
            m_flows;
        ModuleInfo m_frame { .Name = "Frame", .Kind = EModuleKind::Frame };
    };
} // namespace Utils::Benchmark

