#pragma once

#include "utils/benchmark/module_key.hpp"
#include "utils/benchmark/record.hpp"
#include "utils/benchmark/thread_recorder.hpp"
#include "utils/non_copyable.hpp"
#include "utils/time/tick_clock.hpp"

#include <atomic>
#include <bit>
#include <cstdint>
#include <source_location>
#include <string>
#include <utility>

namespace Utils::Benchmark
{
    namespace Detail
    {
        inline void PushInstant(const ModuleInfo& module, ERecordKind kind,
                                uint32_t id) noexcept
        {
            auto& recorder = ThreadRecorder::GetCurrent();

            if (!recorder.IsEnabled())
                return;

            const uint64_t now = Time::TickClock::Now();
            recorder.Push({ .Start = now,
                            .End = now,
                            .Module = &module,
                            .Id = id,
                            .Depth = recorder.GetDepth(),
                            .Kind = kind });
        }
    } // namespace Detail

    class CounterBenchmark : public NonCopyable
    {
    public:
        CounterBenchmark(ModuleKey /*key*/, std::string name,
                         const std::source_location& location)
            : m_info { .Name = std::move(name),
                       .Location = location,
                       .Kind = EModuleKind::Counter }
        { }

        void Set(double value) const noexcept
        {
            auto& recorder = ThreadRecorder::GetCurrent();

            if (!recorder.IsEnabled())
                return;

            recorder.Push({ .Start = Time::TickClock::Now(),
                            .End = std::bit_cast<uint64_t>(value),
                            .Module = &m_info,
                            .Kind = ERecordKind::Counter });
        }

        [[nodiscard]] const ModuleInfo& GetInfo() const noexcept
        {
            return m_info;
        }

    private:
        ModuleInfo m_info;
    };

    class FlowBenchmark : public NonCopyable
    {
    public:
        FlowBenchmark(ModuleKey /*key*/, std::string name,
                      const std::source_location& location)
            : m_info { .Name = std::move(name),
                       .Location = location,
                       .Kind = EModuleKind::Flow }
        { }

        [[nodiscard]] uint32_t Send() const noexcept
        {
            if (!ThreadRecorder::GetCurrent().IsEnabled())
                return 0;

            uint32_t id = 0;
            while (id == 0)
                id = m_nextId.fetch_add(1, std::memory_order_relaxed);

            Detail::PushInstant(m_info, ERecordKind::FlowSend, id);
            return id;
        }

        void Receive(uint32_t id) const noexcept
        {
            if (id != 0)
                Detail::PushInstant(m_info, ERecordKind::FlowReceive, id);
        }

        [[nodiscard]] const ModuleInfo& GetInfo() const noexcept
        {
            return m_info;
        }

    private:
        ModuleInfo m_info;
        mutable std::atomic<uint32_t> m_nextId { 1 };
    };
} // namespace Utils::Benchmark
