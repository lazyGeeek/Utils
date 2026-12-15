#include "utils/threading/thread_usage.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <ctime>
#if defined(__linux__)
#include <sys/resource.h>
#endif
#endif

namespace Utils::Threading
{
    std::chrono::nanoseconds GetCurrentThreadCpuTime() noexcept
    {
#if defined(_WIN32)
        FILETIME creation {};
        FILETIME exit {};
        FILETIME kernel {};
        FILETIME user {};

        if (GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel,
                           &user) == 0)
            return std::chrono::nanoseconds { 0 };

        const auto toTicks = [](const FILETIME& time) {
            return (static_cast<uint64_t>(time.dwHighDateTime) << 32U) |
                   time.dwLowDateTime;
        };

        return std::chrono::nanoseconds(
            static_cast<int64_t>(toTicks(kernel) + toTicks(user)) * 100);
#else
        timespec time {};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0)
            return std::chrono::nanoseconds { 0 };

        return std::chrono::seconds(time.tv_sec) +
               std::chrono::nanoseconds(time.tv_nsec);
#endif
    }

    std::optional<ContextSwitches> GetCurrentThreadSwitches() noexcept
    {
#if defined(__linux__)
        rusage resources {};
        if (getrusage(RUSAGE_THREAD, &resources) != 0)
            return std::nullopt;

        return ContextSwitches {
            .Voluntary = static_cast<uint64_t>(resources.ru_nvcsw),
            .Involuntary = static_cast<uint64_t>(resources.ru_nivcsw)
        };
#else
        return std::nullopt;
#endif
    }

    ThreadUsage GetCurrentThreadUsage() noexcept
    {
        return { .CpuTime = GetCurrentThreadCpuTime(),
                 .Switches = GetCurrentThreadSwitches() };
    }
} // namespace Utils::Threading
