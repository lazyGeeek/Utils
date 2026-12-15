#include "utils/benchmark/recorder_registry.hpp"
#include "utils/benchmark/thread_recorder.hpp"
#include "utils/threading/thread_id.hpp"
#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <latch>
#include <map>
#include <span>
#include <thread>
#include <vector>

namespace Utils::Benchmark
{
    namespace
    {
        std::vector<uint64_t> TakeStarts(ThreadRecorder& recorder)
        {
            std::vector<uint64_t> starts;
            recorder.Collect([&](std::span<const Record> records) {
                for (const auto& record : records)
                    starts.push_back(record.Start);
            });
            return starts;
        }
    } // namespace

    TEST(ThreadRecorderTest, CollectsRecordsInOrder)
    {
        ThreadRecorder recorder({ .ThreadId = 7, .Capacity = 4 });
        EXPECT_EQ(recorder.GetThreadId(), 7U);
        EXPECT_TRUE(TakeStarts(recorder).empty());

        recorder.Push({ .Start = 1 });
        recorder.Push({ .Start = 2 });
        EXPECT_EQ(TakeStarts(recorder), (std::vector<uint64_t> { 1, 2 }));
        EXPECT_TRUE(TakeStarts(recorder).empty());
    }

    TEST(ThreadRecorderTest, CountsDroppedRecords)
    {
        ThreadRecorder recorder({ .ThreadId = 1, .Capacity = 2 });
        for (uint64_t i = 1; i <= 5; ++i)
            recorder.Push({ .Start = i });

        EXPECT_EQ(recorder.GetDroppedCount(), 3U);
        EXPECT_EQ(TakeStarts(recorder), (std::vector<uint64_t> { 1, 2 }));
    }

    TEST(ThreadRecorderTest, CreatesTheBufferWithTheFirstRecord)
    {
        ThreadRecorder recorder({ .ThreadId = 1, .Capacity = 4 });
        EXPECT_FALSE(recorder.HasBuffer());

        recorder.Push({ .Start = 1 });
        EXPECT_TRUE(recorder.HasBuffer());

        // An open recorder keeps its buffer for the next records.
        TakeStarts(recorder);
        EXPECT_TRUE(recorder.HasBuffer());
    }

    TEST(ThreadRecorderTest, FreesTheBufferWhenCollectedAfterClose)
    {
        ThreadRecorder recorder({ .ThreadId = 1, .Capacity = 4 });
        recorder.Push({ .Start = 1 });
        recorder.Close();

        EXPECT_TRUE(recorder.HasBuffer());
        EXPECT_EQ(TakeStarts(recorder), (std::vector<uint64_t> { 1 }));
        EXPECT_FALSE(recorder.HasBuffer());

        recorder.Push({ .Start = 2 });
        EXPECT_FALSE(recorder.HasBuffer());
        EXPECT_EQ(recorder.GetDroppedCount(), 1U);
    }

    TEST(ThreadRecorderTest, CountsDiscardedRecordsAsDropped)
    {
        ThreadRecorder recorder({ .ThreadId = 1, .Capacity = 4 });
        recorder.Push({ .Start = 1 });
        recorder.Push({ .Start = 2 });

        EXPECT_EQ(recorder.Discard(), 2U);
        EXPECT_EQ(recorder.GetDroppedCount(), 2U);
        EXPECT_TRUE(TakeStarts(recorder).empty());
    }

    TEST(ThreadRecorderTest, TracksTheDepthOfScopes)
    {
        ThreadRecorder recorder({ .ThreadId = 1 });
        EXPECT_EQ(recorder.EnterScope(), 0U);
        EXPECT_EQ(recorder.EnterScope(), 1U);
        recorder.LeaveScope();
        EXPECT_EQ(recorder.EnterScope(), 1U);
    }

    TEST(ThreadRecorderTest, KeepsOldRecordsButDropsNewOnesAfterClose)
    {
        ThreadRecorder recorder({ .ThreadId = 1, .Capacity = 4 });
        recorder.SetEnabled(true);
        recorder.Push({ .Start = 1 });
        recorder.Close();
        recorder.Push({ .Start = 2 });

        EXPECT_FALSE(recorder.IsEnabled());
        EXPECT_EQ(recorder.GetDroppedCount(), 1U);
        EXPECT_EQ(TakeStarts(recorder), (std::vector<uint64_t> { 1 }));
        // The buffer is free now.
        EXPECT_TRUE(TakeStarts(recorder).empty());
    }

    TEST(ThreadRecorderTest, EachThreadHasItsOwnRecorder)
    {
        auto& mine = ThreadRecorder::GetCurrent();
        EXPECT_EQ(&mine, &ThreadRecorder::GetCurrent());
        EXPECT_EQ(mine.GetThreadId(), Threading::GetCurrentThreadId());

        ThreadRecorder* other = nullptr;
        uint64_t otherId = 0;
        std::thread([&] {
            other = &ThreadRecorder::GetCurrent();
            otherId = Threading::GetCurrentThreadId();
        }).join();

        ASSERT_NE(other, nullptr);
        EXPECT_NE(other, &mine);
        EXPECT_EQ(other->GetThreadId(), otherId);
        // Closed by the exit of the thread, but not destroyed.
        EXPECT_TRUE(other->IsClosed());
        EXPECT_FALSE(mine.IsClosed());
    }

    TEST(ThreadRecorderTest, RecordingWhileTheThreadExitsIsSafe)
    {
        // Destroyed after the recorder is closed, because it is created first.
        struct RecordsInDestructor
        {
            bool* WasEnabled;
            ~RecordsInDestructor()
            {
                auto& recorder = ThreadRecorder::GetCurrent();
                *WasEnabled = recorder.IsEnabled();
                recorder.Push({});
            }
        };

        auto& registry = RecorderRegistry::Get();
        registry.SetEnabled(true);
        bool usedBefore = true;
        bool notUsedBefore = true;
        std::thread([&] {
            thread_local RecordsInDestructor late { &usedBefore };
            (void)late;
            ThreadRecorder::GetCurrent().Push({});
        }).join();
        registry.SetEnabled(false);
        std::thread([&] {
            thread_local RecordsInDestructor late { &notUsedBefore };
            (void)late;
        }).join();

        EXPECT_FALSE(usedBefore);
        EXPECT_FALSE(notUsedBefore);
    }

    // LeakSanitizer can't find this leak: the buffer stays reachable through
    // the recorder, it is just never freed.
    TEST(RecorderRegistryTest, FreesTheBufferOfAThreadThatExitsWhileOff)
    {
        ThreadRecorder* recorder = nullptr;
        bool hadBuffer = false;
        std::thread([&] {
            recorder = &ThreadRecorder::GetCurrent();
            recorder->Push({ .Start = 1 });
            hadBuffer = recorder->HasBuffer();
        }).join();

        ASSERT_NE(recorder, nullptr);
        EXPECT_TRUE(hadBuffer);
        EXPECT_TRUE(recorder->IsClosed());
        EXPECT_FALSE(recorder->HasBuffer());
        // Not collected, so it must be counted.
        EXPECT_EQ(recorder->GetDroppedCount(), 1U);
    }

    TEST(RecorderRegistryTest, KeepsTheBufferOfAThreadThatExitsWhileOn)
    {
        auto& registry = RecorderRegistry::Get();
        registry.SetEnabled(true);
        ThreadRecorder* recorder = nullptr;
        std::thread([&] {
            recorder = &ThreadRecorder::GetCurrent();
            recorder->Push({ .Start = 1 });
        }).join();
        registry.SetEnabled(false);

        ASSERT_NE(recorder, nullptr);
        EXPECT_TRUE(recorder->HasBuffer());

        std::size_t collected = 0;
        registry.ForEach([&](ThreadRecorder& each) {
            const auto count = each.Collect([](std::span<const Record>) { });
            if (&each == recorder)
                collected = count;
        });
        EXPECT_EQ(collected, 1U);
        EXPECT_FALSE(recorder->HasBuffer());
    }

    TEST(RecorderRegistryTest, KeepsTheBufferWhileCollectingAfterRecording)
    {
        auto& registry = RecorderRegistry::Get();
        registry.SetCollecting(true);
        ThreadRecorder* recorder = nullptr;
        std::thread([&] {
            recorder = &ThreadRecorder::GetCurrent();
            recorder->Push({ .Start = 1 });
        }).join();

        ASSERT_NE(recorder, nullptr);
        EXPECT_TRUE(recorder->HasBuffer());
        EXPECT_EQ(recorder->GetDroppedCount(), 0U);

        // What no collection took is freed and counted.
        registry.SetCollecting(false);
        EXPECT_FALSE(recorder->HasBuffer());
        EXPECT_EQ(recorder->GetDroppedCount(), 1U);
    }

    TEST(RecorderRegistryTest, EnablesExistingAndNewThreads)
    {
        auto& registry = RecorderRegistry::Get();
        auto& mine = ThreadRecorder::GetCurrent();
        EXPECT_FALSE(mine.IsEnabled());

        registry.SetEnabled(true);
        EXPECT_TRUE(mine.IsEnabled());
        bool other = false;
        std::thread([&] {
            other = ThreadRecorder::GetCurrent().IsEnabled();
        }).join();
        EXPECT_TRUE(other);

        registry.SetEnabled(false);
        EXPECT_FALSE(mine.IsEnabled());
    }

    // Every record must be collected or counted as dropped, also the last ones
    // of threads that exit while the collector is running.
    TEST(RecorderRegistryTest, LosesNothingWithSeveralThreads)
    {
        constexpr uint64_t ThreadCount = 4;
        constexpr uint64_t RecordsPerThread = 100'000;

        struct Result
        {
            uint64_t Collected = 0;
            uint64_t Last = 0;
            bool InOrder = true;
        };
        std::map<const ThreadRecorder*, Result> results;

        auto& registry = RecorderRegistry::Get();
        // Remove what other tests left behind.
        registry.ForEach([](ThreadRecorder& recorder) {
            recorder.Collect([](std::span<const Record>) { });
        });

        std::vector<ThreadRecorder*> recorders(ThreadCount);
        std::atomic<uint64_t> running = ThreadCount;
        std::latch ready(ThreadCount);
        std::vector<std::jthread> threads;
        threads.reserve(ThreadCount);
        for (uint64_t t = 0; t < ThreadCount; ++t) {
            threads.emplace_back([&, t] {
                auto& recorder = ThreadRecorder::GetCurrent();
                recorders[t] = &recorder;
                ready.arrive_and_wait();
                for (uint64_t i = 1; i <= RecordsPerThread; ++i)
                    recorder.Push({ .Start = i });
                running.fetch_sub(1);
            });
        }

        const auto collect = [&] {
            registry.ForEach([&](ThreadRecorder& recorder) {
                recorder.Collect([&](std::span<const Record> records) {
                    auto& result = results[&recorder];
                    for (const auto& record : records) {
                        result.InOrder =
                            result.InOrder && record.Start > result.Last;
                        result.Last = record.Start;
                    }
                    result.Collected += records.size();
                });
            });
        };
        while (running.load() != 0)
            collect();
        threads.clear(); // Joins them.
        collect();

        for (const auto* recorder : recorders) {
            EXPECT_TRUE(results[recorder].InOrder);
            EXPECT_EQ(results[recorder].Collected + recorder->GetDroppedCount(),
                      RecordsPerThread);
        }
    }
} // namespace Utils::Benchmark
