#include "utils/time/tick_clock.hpp"

#include <limits>
#include <stdexcept>

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

namespace Utils::Time
{
    bool TickClock::IsInvariant() noexcept
    {
#if defined(__x86_64__) || defined(__i386__)
        constexpr unsigned PowerManagementLeaf = 0x80000007U;
        constexpr unsigned InvariantTscBit = 1U << 8U;

        unsigned eax = 0;
        unsigned ebx = 0;
        unsigned ecx = 0;
        unsigned edx = 0;
        return __get_cpuid(PowerManagementLeaf, &eax, &ebx, &ecx, &edx) != 0 &&
               (edx & InvariantTscBit) != 0;
#else
        // Guaranteed by the ARM architecture and by SteadyClock.
        return true;
#endif
    }

    bool TickClock::IsHypervisorPresent() noexcept
    {
#if defined(__x86_64__) || defined(__i386__)
        constexpr unsigned FeatureLeaf = 1;
        constexpr unsigned HypervisorBit = 1U << 31U;

        unsigned eax = 0;
        unsigned ebx = 0;
        unsigned ecx = 0;
        unsigned edx = 0;
        return __get_cpuid(FeatureLeaf, &eax, &ebx, &ecx, &edx) != 0 &&
               (ecx & HypervisorBit) != 0;
#else
        return false;
#endif
    }

    ClockSample ClockSample::Take() noexcept
    {
        constexpr int Attempts = 16;

        ClockSample best;
        uint64_t shortest = std::numeric_limits<uint64_t>::max();

        for (int i = 0; i < Attempts; ++i) {
            const uint64_t before = TickClock::Now();
            const auto time = SteadyClock::now();
            const uint64_t duration = TickClock::Now() - before;

            if (duration < shortest) {
                shortest = duration;
                best = { .Ticks = before + (duration / 2), .Time = time };
            }
        }
        return best;
    }

    TickConverter::TickConverter(const ClockSample& begin,
                                 const ClockSample& end)
    {
        if (end.Ticks <= begin.Ticks || end.Time <= begin.Time)
            throw std::invalid_argument("The end must be later than the begin");

        const std::chrono::duration<double, std::nano> time =
            end.Time - begin.Time;

        m_nanosecondsPerTick =
            time.count() / static_cast<double>(end.Ticks - begin.Ticks);
    }
} // namespace Utils::Time
