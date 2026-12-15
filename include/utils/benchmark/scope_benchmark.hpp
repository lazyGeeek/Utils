#pragma once

#include "utils/benchmark/module_key.hpp"
#include "utils/benchmark/record.hpp"
#include "utils/benchmark/thread_recorder.hpp"
#include "utils/compiler.hpp"
#include "utils/non_copyable.hpp"
#include "utils/threading/thread_usage.hpp"
#include "utils/time/tick_clock.hpp"

#include <concepts>
#include <cstdint>
#include <functional>
#include <source_location>
#include <string>
#include <type_traits>
#include <utility>

namespace Utils::Benchmark
{
    template <bool MeasureCpuTime>
    class BasicScopeMeasurement;

    namespace Detail
    {
        [[nodiscard]] Threading::ThreadUsage BeginThreadUsage() noexcept;
        void
        EndThreadUsage(const BasicScopeMeasurement<true>& measurement) noexcept;

        struct NoThreadUsage
        {
        };
    } // namespace Detail

    template <bool MeasureCpuTime>
    class BasicScopeMeasurement
    {
    public:
        explicit BasicScopeMeasurement(const ModuleInfo& module) noexcept
        {
            auto& recorder = ThreadRecorder::GetCurrent();

            if (!recorder.IsEnabled())
                return;

            m_recorder = &recorder;
            m_module = &module;
            m_depth = recorder.EnterScope();

            if constexpr (MeasureCpuTime)
                m_usage = Detail::BeginThreadUsage();

            m_start = Time::TickClock::Now();
        }

        ~BasicScopeMeasurement()
        {
            if (m_recorder == nullptr)
                return;

            const uint64_t end = Time::TickClock::Now();

            m_recorder->LeaveScope();

            if constexpr (MeasureCpuTime)
                Detail::EndThreadUsage(*this);

            m_recorder->Push({ .Start = m_start,
                               .End = end,
                               .Module = m_module,
                               .Depth = m_depth,
                               .Kind = ERecordKind::Scope });
        }

        BasicScopeMeasurement(const BasicScopeMeasurement&) = delete;
        BasicScopeMeasurement(BasicScopeMeasurement&&) = delete;
        BasicScopeMeasurement& operator=(const BasicScopeMeasurement&) = delete;
        BasicScopeMeasurement& operator=(BasicScopeMeasurement&&) = delete;

    private:
        friend void Detail::EndThreadUsage(
            const BasicScopeMeasurement<true>& measurement) noexcept;

        ThreadRecorder* m_recorder = nullptr;
        const ModuleInfo* m_module = nullptr;
        uint64_t m_start = 0;
        uint16_t m_depth = 0;
        UTILS_NO_UNIQUE_ADDRESS std::conditional_t<
            MeasureCpuTime, Threading::ThreadUsage, Detail::NoThreadUsage>
            m_usage;
    };

    using ScopeMeasurement = BasicScopeMeasurement<false>;
    using CpuScopeMeasurement = BasicScopeMeasurement<true>;

    template <bool MeasureCpuTime>
    class BasicScopeBenchmark : public NonCopyable
    {
    public:
        using Measurement = BasicScopeMeasurement<MeasureCpuTime>;

        BasicScopeBenchmark(ModuleKey /*key*/, std::string name,
                            const std::source_location& location)
            : m_info { .Name = std::move(name),
                       .Location = location,
                       .Kind = EModuleKind::Scope,
                       .MeasureCpuTime = MeasureCpuTime }
        { }

        [[nodiscard]] Measurement Measure() const noexcept
        {
            return Measurement(m_info);
        }

        template <std::invocable Function>
        decltype(auto) Measure(Function&& function) const
        {
            const Measurement measurement(m_info);
            return std::invoke(std::forward<Function>(function));
        }

        [[nodiscard]] const ModuleInfo& GetInfo() const noexcept
        {
            return m_info;
        }

    private:
        ModuleInfo m_info;
    };

    using ScopeBenchmark = BasicScopeBenchmark<false>;
    using CpuScopeBenchmark = BasicScopeBenchmark<true>;
} // namespace Utils::Benchmark
