#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace Utils::Threading
{
    struct ContextSwitches
    {
        uint64_t Voluntary = 0;
        uint64_t Involuntary = 0;
    };

    struct ThreadUsage
    {
        std::chrono::nanoseconds CpuTime { 0 };
        std::optional<ContextSwitches> Switches;
    };

    [[nodiscard]] std::chrono::nanoseconds GetCurrentThreadCpuTime() noexcept;

    [[nodiscard]] std::optional<ContextSwitches>
    GetCurrentThreadSwitches() noexcept;

    [[nodiscard]] ThreadUsage GetCurrentThreadUsage() noexcept;
} // namespace Utils::Threading
