#include "utils/benchmark/scope_benchmark.hpp"

namespace Utils::Benchmark::Detail
{
    Threading::ThreadUsage BeginThreadUsage() noexcept
    {
        Threading::ThreadUsage usage;
        usage.Switches = Threading::GetCurrentThreadSwitches();
        usage.CpuTime = Threading::GetCurrentThreadCpuTime();
        return usage;
    }

    void EndThreadUsage(const CpuScopeMeasurement& measurement) noexcept
    {
        const Threading::ThreadUsage end {
            .CpuTime = Threading::GetCurrentThreadCpuTime(),
            .Switches = Threading::GetCurrentThreadSwitches()
        };

        const auto& begin = measurement.m_usage;
        auto& recorder = *measurement.m_recorder;

        recorder.Push({ .Start = static_cast<uint64_t>(begin.CpuTime.count()),
                        .End = static_cast<uint64_t>(end.CpuTime.count()),
                        .Module = measurement.m_module,
                        .Depth = measurement.m_depth,
                        .Kind = ERecordKind::CpuTime });

        if (begin.Switches && end.Switches) {
            recorder.Push(
                { .Start = end.Switches->Voluntary - begin.Switches->Voluntary,
                  .End =
                      end.Switches->Involuntary - begin.Switches->Involuntary,
                  .Module = measurement.m_module,
                  .Depth = measurement.m_depth,
                  .Kind = ERecordKind::ContextSwitches });
        }
    }
} // namespace Utils::Benchmark::Detail
