#pragma once

#include "utils/benchmark/benchmark_manager.hpp"
#include "utils/benchmark/capture.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace Utils::Benchmark::Testing
{
    class TempDirectory
    {
    public:
        TempDirectory()
        {
            static std::atomic<int> counter { 0 };
            const auto unique =
                std::chrono::steady_clock::now().time_since_epoch().count();
            m_path = std::filesystem::temp_directory_path() /
                     ("utils_benchmark_" + std::to_string(unique) + "_" +
                      std::to_string(counter++));
            std::filesystem::create_directories(m_path);
        }

        ~TempDirectory()
        {
            // remove_all can still throw std::bad_alloc.
            try {
                std::error_code error;
                std::filesystem::remove_all(m_path, error);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch): best-effort cleanup.
            catch (...) {
            }
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory(TempDirectory&&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;
        TempDirectory& operator=(TempDirectory&&) = delete;

        [[nodiscard]] const std::filesystem::path& GetPath() const noexcept
        {
            return m_path;
        }

    private:
        std::filesystem::path m_path;
    };

    struct StopOnExit
    {
        StopOnExit() = default;
        ~StopOnExit()
        {
            [[maybe_unused]] const auto stopped =
                BenchmarkManager::Get().Stop();
        }

        StopOnExit(const StopOnExit&) = delete;
        StopOnExit(StopOnExit&&) = delete;
        StopOnExit& operator=(const StopOnExit&) = delete;
        StopOnExit& operator=(StopOnExit&&) = delete;
    };

    inline Capture MakeCapture(uint64_t durationTicks)
    {
        Capture capture;
        const Time::SteadyClock::time_point start;
        capture.Session.Start = { .Ticks = 1'000'000, .Time = start };
        capture.End = { .Ticks = 1'000'000 + durationTicks,
                        .Time =
                            start + std::chrono::nanoseconds(durationTicks) };
        capture.Complete = true;
        return capture;
    }

    inline uint32_t AddModule(Capture& capture, std::string name,
                              EModuleKind kind = EModuleKind::Scope)
    {
        capture.Modules.push_back({ .Name = std::move(name), .Kind = kind });
        return static_cast<uint32_t>(capture.Modules.size() - 1);
    }

    struct TestRecord
    {
        ERecordKind Kind = ERecordKind::Scope;
        uint32_t Module = 0;
        uint64_t Start = 0;
        uint64_t End = 0;
        uint16_t Depth = 0;
        uint32_t Id = 0;
    };

    inline void AddThread(Capture& capture, uint64_t id, std::string name,
                          const std::vector<TestRecord>& records)
    {
        const auto index = static_cast<uint32_t>(capture.Threads.size());
        auto& thread = capture.GetThread(index);
        thread.Info = { .Index = index, .Id = id, .Name = std::move(name) };

        const uint64_t start = capture.Session.Start.Ticks;
        for (const auto& record : records) {
            const bool rawStart = record.Kind == ERecordKind::CpuTime ||
                                  record.Kind == ERecordKind::ContextSwitches;
            const bool rawEnd = rawStart || record.Kind == ERecordKind::Counter;
            thread.Records.push_back(
                { .Start = rawStart ? record.Start : start + record.Start,
                  .End = rawEnd ? record.End : start + record.End,
                  .Module = record.Module,
                  .Id = record.Id,
                  .Depth = record.Depth,
                  .Kind = record.Kind });
        }
    }
} // namespace Utils::Benchmark::Testing
