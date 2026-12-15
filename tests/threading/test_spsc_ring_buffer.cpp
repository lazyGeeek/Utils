#include "utils/threading/spsc_ring_buffer.hpp"
#include <gtest/gtest.h>

#include <atomic>
#include <bit>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Utils::Threading
{
    namespace
    {
        std::vector<int> TakeAll(SpscRingBuffer<int>& buffer)
        {
            std::vector<int> result;

            buffer.Consume([&](std::span<const int> items) {
                result.insert(result.end(), items.begin(), items.end());
            });

            return result;
        }
    } // namespace

    TEST(SpscRingBufferTest, RoundsCapacityUpToPowerOfTwo)
    {
        EXPECT_EQ(SpscRingBuffer<int>(0).GetCapacity(), 1U);
        EXPECT_EQ(SpscRingBuffer<int>(4).GetCapacity(), 4U);
        EXPECT_EQ(SpscRingBuffer<int>(5).GetCapacity(), 8U);
    }

    TEST(SpscRingBufferTest, ReturnsItemsInOrderAndOnlyOnce)
    {
        SpscRingBuffer<int> buffer(4);

        EXPECT_TRUE(buffer.TryPush(1));
        EXPECT_TRUE(buffer.TryPush(2));

        EXPECT_EQ(TakeAll(buffer), (std::vector { 1, 2 }));
        EXPECT_TRUE(TakeAll(buffer).empty());
    }

    TEST(SpscRingBufferTest, RejectsItemsWhileFull)
    {
        SpscRingBuffer<int> buffer(2);

        EXPECT_TRUE(buffer.TryPush(1));
        EXPECT_TRUE(buffer.TryPush(2));
        EXPECT_FALSE(buffer.TryPush(3));

        EXPECT_EQ(TakeAll(buffer), (std::vector { 1, 2 }));
        EXPECT_TRUE(buffer.TryPush(4));
        EXPECT_EQ(TakeAll(buffer), (std::vector { 4 }));
    }

    TEST(SpscRingBufferTest, KeepsTheOrderAtTheEndOfTheBuffer)
    {
        SpscRingBuffer<int> buffer(4);

        for (int i = 0; i < 3; ++i)
            ASSERT_TRUE(buffer.TryPush(i));
        TakeAll(buffer);

        // Starts at the last position and continues at the first one.
        for (int i = 10; i < 14; ++i)
            ASSERT_TRUE(buffer.TryPush(i));
        EXPECT_EQ(TakeAll(buffer), (std::vector { 10, 11, 12, 13 }));
    }

    TEST(SpscRingBufferTest, TransfersEverythingBetweenThreads)
    {
        constexpr uint64_t Count = 200'000;
        SpscRingBuffer<uint64_t> buffer(64);

        std::thread producer([&] {
            for (uint64_t i = 0; i < Count; ++i) {
                while (!buffer.TryPush(i))
                    std::this_thread::yield();
            }
        });

        uint64_t expected = 0;
        bool inOrder = true;

        while (expected < Count) {
            const auto count =
                buffer.Consume([&](std::span<const uint64_t> items) {
                    for (const uint64_t item : items)
                        inOrder = (item == expected++) && inOrder;
                });

            if (count == 0)
                std::this_thread::yield();
        }

        producer.join();

        EXPECT_TRUE(inOrder);
        EXPECT_EQ(expected, Count);
    }

    TEST(SpscRingBufferTest, ThrowsIfTheCapacityCannotBeAPowerOfTwo)
    {
        constexpr std::size_t Max = std::numeric_limits<std::size_t>::max();
        constexpr std::size_t Largest = std::bit_floor(Max);

        EXPECT_THROW(SpscRingBuffer<int> { Largest + 1 }, std::length_error);
        EXPECT_THROW(SpscRingBuffer<int> { Max }, std::length_error);
    }
} // namespace Utils::Threading
