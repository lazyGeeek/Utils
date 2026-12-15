#pragma once

#include "utils/time/utils.hpp"

#include <cstdint>

namespace Utils::Time
{
    class TickClock
    {
    public:
        [[nodiscard]] static uint64_t Now() noexcept
        {
#if defined(__x86_64__) || defined(__i386__)
            return __builtin_ia32_rdtsc();
#elif defined(__aarch64__)
            uint64_t ticks = 0;
            __asm__ volatile("mrs %0, cntvct_el0" : "=r"(ticks));
            return ticks;
#else
            return static_cast<uint64_t>(
                SteadyClock::now().time_since_epoch().count());
#endif
        }

        [[nodiscard]] static bool IsInvariant() noexcept;
        [[nodiscard]] static bool IsHypervisorPresent() noexcept;
    };

    struct ClockSample
    {
        uint64_t Ticks = 0;
        SteadyClock::time_point Time;

        [[nodiscard]] static ClockSample Take() noexcept;
    };

    class TickConverter
    {
    public:
        TickConverter(const ClockSample& begin, const ClockSample& end);

        [[nodiscard]] double ToNanoseconds(uint64_t ticks) const noexcept
        {
            return static_cast<double>(ticks) * m_nanosecondsPerTick;
        }

        [[nodiscard]] double GetNanosecondsPerTick() const noexcept
        {
            return m_nanosecondsPerTick;
        }

    private:
        double m_nanosecondsPerTick = 0.0;
    };
} // namespace Utils::Time
