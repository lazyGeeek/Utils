#include "utils/threading/thread_id.hpp"
#include <gtest/gtest.h>

#include <thread>

namespace Utils::Threading
{
    TEST(ThreadIdTest, StaysTheSameOnOneThread)
    {
        EXPECT_NE(GetCurrentThreadId(), 0U);
        EXPECT_EQ(GetCurrentThreadId(), GetCurrentThreadId());
    }

    TEST(ThreadIdTest, DiffersBetweenThreads)
    {
        uint64_t other = 0;
        std::thread([&] { other = GetCurrentThreadId(); }).join();

        EXPECT_NE(other, 0U);
        EXPECT_NE(other, GetCurrentThreadId());
    }
} // namespace Utils::Threading
