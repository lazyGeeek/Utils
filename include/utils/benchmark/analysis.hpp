#pragma once

#include "utils/benchmark/capture.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace Utils::Benchmark
{
    class Histogram
    {
    public:
        void Add(double nanoseconds);
        void Merge(const Histogram& other);

        [[nodiscard]] double GetPercentile(double percentile) const;

        [[nodiscard]] uint64_t GetCount() const noexcept
        {
            return m_count;
        }

        [[nodiscard]] double GetTotal() const noexcept
        {
            return m_total;
        }

        [[nodiscard]] double GetMin() const noexcept
        {
            return m_count != 0 ? m_min : 0.0;
        }

        [[nodiscard]] double GetMax() const noexcept
        {
            return m_count != 0 ? m_max : 0.0;
        }

    private:
        static constexpr unsigned SubBucketBits = 5;
        static constexpr uint64_t SubBuckets = 1U << SubBucketBits;

        [[nodiscard]] static std::size_t getBucket(uint64_t value) noexcept;
        [[nodiscard]] static double getBucketValue(std::size_t bucket) noexcept;

        std::vector<uint64_t> m_buckets;
        uint64_t m_count = 0;
        double m_total = 0.0;
        double m_min = std::numeric_limits<double>::max();
        double m_max = 0.0;
    };

    struct DurationStats
    {
        uint64_t Count = 0;
        double TotalNs = 0.0;
        double MinNs = 0.0;
        double MaxNs = 0.0;
        double P50Ns = 0.0;
        double P95Ns = 0.0;
        double P99Ns = 0.0;

        [[nodiscard]] double GetMeanNs() const noexcept
        {
            return Count != 0 ? TotalNs / static_cast<double>(Count) : 0.0;
        }

        [[nodiscard]] static DurationStats From(const Histogram& histogram);
    };

    inline constexpr uint32_t AllThreads = std::numeric_limits<uint32_t>::max();
    inline constexpr uint32_t NoModule = std::numeric_limits<uint32_t>::max();

    struct ScopeStats
    {
        uint32_t Module = 0;
        uint32_t Thread = AllThreads;
        DurationStats Inclusive {};

        double SelfNs = 0.0;
        double BlockedNs = 0.0;
        double WaitingNs = 0.0;

        uint64_t CpuMeasured = 0;
        double CpuNs = 0.0;
        double OffCpuNs = 0.0;
        uint64_t VoluntarySwitches = 0;
        uint64_t InvoluntarySwitches = 0;
    };

    struct CallNode
    {
        uint32_t Module = NoModule;
        uint32_t Parent = 0;
        uint64_t Count = 0;
        double TotalNs = 0.0;
        double SelfNs = 0.0;
        std::vector<uint32_t> Children {};
    };

    struct Blocker
    {
        uint32_t WaitingThread = 0;
        uint32_t HoldingThread = 0;
        uint32_t HoldingScope = NoModule;
        uint64_t Count = 0;
        double WaitNs = 0.0;
    };

    struct LockStats
    {
        uint32_t Module = 0;
        DurationStats Hold {};
        DurationStats SharedHold {};
        DurationStats Wait {};
        DurationStats ConditionWait {};
        std::vector<Blocker> Blockers {};
    };

    struct FlowStats
    {
        uint32_t Module = 0;
        uint64_t Sent = 0;
        DurationStats Latency {};
        uint64_t OtherThread = 0;
    };

    struct CounterStats
    {
        uint32_t Module = 0;
        uint64_t Count = 0;
        double Min = 0.0;
        double Max = 0.0;
        double Mean = 0.0;
        double Last = 0.0;
    };

    struct Frame
    {
        double StartNs = 0.0;
        double DurationNs = 0.0;
    };

    struct FrameStats
    {
        uint32_t Thread = 0;
        DurationStats Frames {};
        std::vector<Frame> Slowest {};
    };

    struct Analysis
    {
        double DurationNs = 0.0;
        double NanosecondsPerTick = 0.0;
        uint64_t Records = 0;
        uint64_t DroppedRecords = 0;

        uint64_t Measurements = 0;
        uint64_t CpuMeasurements = 0;
        double OverheadNs = 0.0;
        double TopLevelNs = 0.0;

        std::vector<ScopeStats> Scopes;
        std::vector<CallNode> CallTree;
        std::vector<LockStats> Locks;
        std::vector<FlowStats> Flows;
        std::vector<CounterStats> Counters;
        std::vector<FrameStats> Frames;
    };

    [[nodiscard]] Analysis Analyze(const Capture& capture);
} // namespace Utils::Benchmark
