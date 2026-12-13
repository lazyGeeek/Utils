#include "utils/time/tick_clock.hpp"
#include <gtest/gtest.h>

#include <chrono>
#include <stdexcept>
#include <thread>

namespace Utils::Time
{
    using namespace std::chrono_literals;

    TEST(TickClockTest, NeverRunsBackwards)
    {
        uint64_t previous = TickClock::Now();

        for (int i = 0; i < 1000; ++i) {
            const uint64_t now = TickClock::Now();
            ASSERT_GE(now, previous);
            previous = now;
        }
    }

    TEST(TickConverterTest, UsesTheSpeedBetweenTheSamples)
    {
        const SteadyClock::time_point start;

        // 3000 ticks in 1000 ns.
        const TickConverter converter({ .Ticks = 500, .Time = start },
                                      { .Ticks = 3500, .Time = start + 1us });

        EXPECT_DOUBLE_EQ(converter.GetNanosecondsPerTick(), 1.0 / 3.0);
        EXPECT_DOUBLE_EQ(converter.ToNanoseconds(0), 0.0);
        EXPECT_DOUBLE_EQ(converter.ToNanoseconds(6000), 2000.0);
    }

    TEST(TickConverterTest, RejectsSamplesInTheWrongOrder)
    {
        const SteadyClock::time_point start;
        const ClockSample early { .Ticks = 1, .Time = start };
        const ClockSample late { .Ticks = 2, .Time = start + 1ns };

        EXPECT_THROW(TickConverter(late, early), std::invalid_argument);
        EXPECT_THROW(TickConverter(early, early), std::invalid_argument);
    }

    TEST(TickConverterTest, AgreesWithSteadyClock)
    {
        const auto begin = ClockSample::Take();
        std::this_thread::sleep_for(20ms);

        const auto middle = ClockSample::Take();
        std::this_thread::sleep_for(20ms);

        const auto end = ClockSample::Take();

        // Predict the second half from the speed in the first half.
        const TickConverter converter(begin, middle);
        const std::chrono::duration<double, std::nano> expected =
            end.Time - middle.Time;

        EXPECT_NEAR(converter.ToNanoseconds(end.Ticks - middle.Ticks),
                    expected.count(), expected.count() * 0.05);
    }
} // namespace Utils::Time
