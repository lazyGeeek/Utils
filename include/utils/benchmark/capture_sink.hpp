#pragma once

#include "utils/benchmark/record.hpp"
#include "utils/time/tick_clock.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace Utils::Benchmark
{
    struct SessionInfo
    {
        Time::ClockSample Start {};
        double MeasurementCostNs = 0.0;
        double CpuMeasurementCostNs = 0.0;
        bool InvariantClock = true;
        bool HypervisorPresent = false;
        bool OptimizedLibrary = true;
    };

    struct ThreadInfo
    {
        uint32_t Index = 0;
        uint64_t Id = 0;
        std::string Name {};
        uint64_t DroppedRecords = 0;
    };

    class ICaptureSink
    {
    public:
        virtual ~ICaptureSink() = default;

        virtual void Begin(const SessionInfo& session) = 0;

        virtual void Write(uint32_t threadIndex,
                           std::span<const Record> records) = 0;

        virtual void End(const Time::ClockSample& end,
                         std::span<const ThreadInfo> threads) = 0;

    protected:
        ICaptureSink() = default;
        ICaptureSink(const ICaptureSink&) = default;
        ICaptureSink(ICaptureSink&&) = default;
        ICaptureSink& operator=(const ICaptureSink&) = default;
        ICaptureSink& operator=(ICaptureSink&&) = default;
    };
} // namespace Utils::Benchmark
