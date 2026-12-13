#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>

#include "utils/time/global_clock.hpp"

using namespace std::chrono_literals;

namespace Utils::Time
{
    TEST(GlobalClockTest, DurationIncreasesAfterConstruction)
    {
        GlobalClock clock;

        std::this_thread::sleep_for(15ms);

        EXPECT_GE(clock.GetDurationMillisec(), 5.0);
    }

    TEST(GlobalClockTest, StartResetsDuration)
    {
        GlobalClock clock;

        std::this_thread::sleep_for(25ms);
        clock.Start();

        EXPECT_LT(clock.GetDurationMillisec(), 15.0);
    }

    TEST(GlobalClockTest, UpdateDeltaReportsElapsedTimeSincePreviousUpdate)
    {
        GlobalClock clock;

        std::this_thread::sleep_for(10ms);
        clock.UpdateDelta();

        const double firstDelta = clock.GetDeltaMillisec();
        EXPECT_GE(firstDelta, 5.0);

        std::this_thread::sleep_for(20ms);
        clock.UpdateDelta();

        const double secondDelta = clock.GetDeltaMillisec();
        EXPECT_GE(secondDelta, 10.0);
    }

    TEST(GlobalClockTest, DeltaIsNearZeroImmediatelyAfterUpdate)
    {
        GlobalClock clock;

        clock.UpdateDelta();

        EXPECT_LT(clock.GetDeltaMillisec(), 5.0);
    }

    TEST(GlobalClockTest, StartResetsDelta)
    {
        GlobalClock clock;

        std::this_thread::sleep_for(50ms);
        clock.UpdateDelta();
        std::this_thread::sleep_for(50ms);
        clock.Start();
        EXPECT_EQ(clock.GetDeltaMillisec(), 0.0);

        clock.UpdateDelta();
        EXPECT_LT(clock.GetDeltaMillisec(), 40.0);
    }

    TEST(GlobalClockTest, DeltaKeepsFractionsOfAMillisecond)
    {
        GlobalClock clock;

        // A whole number of milliseconds every time would mean truncation.
        bool hasFraction = false;
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(100us);
            clock.UpdateDelta();
            const double delta = clock.GetDeltaMillisec();
            hasFraction = hasFraction || delta != std::floor(delta);
        }

        EXPECT_TRUE(hasFraction);
    }

    TEST(GlobalClockTest, CanBeUsedFromSeveralThreads)
    {
        GlobalClock clock;

        std::thread updater([&clock] {
            for (int i = 0; i < 1000; ++i) {
                clock.UpdateDelta();
                if (i % 100 == 0)
                    clock.Start();
            }
        });

        int negativeValues = 0;
        for (int i = 0; i < 1000; ++i) {
            if (clock.GetDeltaMillisec() < 0.0 ||
                clock.GetDurationMillisec() < 0.0)
                ++negativeValues;
        }
        updater.join();

        EXPECT_EQ(negativeValues, 0);
    }
} // namespace Utils::Time

