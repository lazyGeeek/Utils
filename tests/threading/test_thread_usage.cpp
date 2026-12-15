#include "utils/threading/thread_usage.hpp"
#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace Utils::Threading
{
    using namespace std::chrono_literals;

    TEST(ThreadUsageTest, CountsTimeOnTheCpu)
    {
        const auto before = GetCurrentThreadCpuTime();
        const auto end = std::chrono::steady_clock::now() + 50ms;
        while (std::chrono::steady_clock::now() < end) {
        }
        const auto after = GetCurrentThreadCpuTime();

        EXPECT_GT(after - before, 20ms);
    }

    TEST(ThreadUsageTest, DoesNotCountSleep)
    {
        const auto before = GetCurrentThreadUsage();
        std::this_thread::sleep_for(50ms);
        const auto after = GetCurrentThreadUsage();

        EXPECT_LT(after.CpuTime - before.CpuTime, 20ms);
#ifdef __linux__
        // A plain check, not ASSERT_TRUE: older clang-tidy versions can't
        // see through gtest's macros and report the accesses below.
        if (!before.Switches || !after.Switches)
            FAIL() << "context switch counts are missing on Linux";
        EXPECT_GT(after.Switches->Voluntary, before.Switches->Voluntary);
#else
        EXPECT_FALSE(after.Switches.has_value());
#endif
    }
} // namespace Utils::Threading
