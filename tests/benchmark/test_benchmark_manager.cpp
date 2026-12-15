#include "utils/benchmark/benchmark_manager.hpp"
#include "utils/threading/thread_id.hpp"
#include "utils/threading/thread_name.hpp"
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace Utils::Benchmark
{
    namespace
    {
        class MemorySink : public ICaptureSink
        {
        public:
            void Begin(const SessionInfo& session) override
            {
                Began = true;
                Start = session.Start;
            }

            void Write(uint32_t threadIndex,
                       std::span<const Record> records) override
            {
                auto& stored = Records[threadIndex];
                stored.insert(stored.end(), records.begin(), records.end());
            }

            void End(const Time::ClockSample& end,
                     std::span<const ThreadInfo> threads) override
            {
                Ended = true;
                Finish = end;
                Threads.assign(threads.begin(), threads.end());
            }

            [[nodiscard]] const ThreadInfo* FindThread(uint64_t id) const
            {
                for (const auto& thread : Threads) {
                    if (thread.Id == id)
                        return &thread;
                }
                return nullptr;
            }

            [[nodiscard]] std::vector<Record>
            RecordsOf(const ModuleInfo& module) const
            {
                std::vector<Record> result;
                for (const auto& [index, records] : Records) {
                    for (const auto& record : records) {
                        if (record.Module == &module)
                            result.push_back(record);
                    }
                }
                return result;
            }

            bool Began = false;
            bool Ended = false;
            Time::ClockSample Start;
            Time::ClockSample Finish;
            std::map<uint32_t, std::vector<Record>> Records;
            std::vector<ThreadInfo> Threads;
        };

        // Ends the session also when a test fails early.
        class SessionGuard
        {
        public:
            explicit SessionGuard(BenchmarkSettings settings = {})
                : m_sink { std::make_shared<MemorySink>() }
            {
                settings.Sink = m_sink;
                Started = BenchmarkManager::Get().Start(settings).has_value();
            }

            ~SessionGuard()
            {
                [[maybe_unused]] const auto stopped =
                    BenchmarkManager::Get().Stop();
            }

            SessionGuard(const SessionGuard&) = delete;
            SessionGuard(SessionGuard&&) = delete;
            SessionGuard& operator=(const SessionGuard&) = delete;
            SessionGuard& operator=(SessionGuard&&) = delete;

            MemorySink& Stop()
            {
                EXPECT_TRUE(BenchmarkManager::Get().Stop().has_value());
                return *m_sink;
            }

            bool Started = false;

        private:
            std::shared_ptr<MemorySink> m_sink;
        };
    } // namespace

    TEST(BenchmarkManagerTest, RejectsInvalidSettings)
    {
        auto& manager = BenchmarkManager::Get();
        const auto sink = std::make_shared<MemorySink>();

        EXPECT_EQ(manager.Start({}).error(), EBenchmarkError::InvalidSettings);
        EXPECT_EQ(
            manager.Start({ .Sink = sink, .RecordsPerThread = 0 }).error(),
            EBenchmarkError::InvalidSettings);
        EXPECT_EQ(manager
                      .Start({ .Sink = sink,
                               .RecordsPerThread =
                                   BenchmarkManager::MaxRecordsPerThread + 1 })
                      .error(),
                  EBenchmarkError::InvalidSettings);
        EXPECT_FALSE(manager.IsRunning());
        EXPECT_FALSE(sink->Began);
    }

    TEST(BenchmarkManagerTest, AllowsOneSessionAtATime)
    {
        auto& manager = BenchmarkManager::Get();
        EXPECT_EQ(manager.Stop().error(), EBenchmarkError::NotRunning);

        SessionGuard session;
        ASSERT_TRUE(session.Started);
        EXPECT_TRUE(manager.IsRunning());
        EXPECT_EQ(
            manager.Start({ .Sink = std::make_shared<MemorySink>() }).error(),
            EBenchmarkError::AlreadyRunning);

        const auto& sink = session.Stop();
        EXPECT_TRUE(sink.Began);
        EXPECT_TRUE(sink.Ended);
        EXPECT_FALSE(manager.IsRunning());
    }

    TEST(BenchmarkManagerTest, ReturnsTheSameModuleForTheSameName)
    {
        auto& manager = BenchmarkManager::Get();
        auto& first = manager.CreateScope("Manager.SameName");
        const uint32_t line = std::source_location::current().line();
        auto& second = manager.CreateScope("Manager.SameName");

        EXPECT_EQ(&first, &second);
        EXPECT_EQ(first.GetInfo().Name, "Manager.SameName");
        // The module keeps the place where it was created first.
        EXPECT_EQ(first.GetInfo().Location.line(), line - 1);
        EXPECT_NE(&manager.CreateScope("Manager.OtherName"), &first);
    }

    TEST(BenchmarkManagerTest, RecordsOnlyDuringASession)
    {
        auto& module = BenchmarkManager::Get().CreateScope("Manager.Session");
        {
            const auto before = module.Measure();
        }

        SessionGuard session;
        ASSERT_TRUE(session.Started);
        {
            const auto during = module.Measure();
        }
        const auto& sink = session.Stop();
        {
            const auto after = module.Measure();
        }

        const auto records = sink.RecordsOf(module.GetInfo());
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].Kind, ERecordKind::Scope);
        EXPECT_LE(sink.Start.Ticks, records[0].Start);
        EXPECT_LE(records[0].Start, records[0].End);
        EXPECT_LE(records[0].End, sink.Finish.Ticks);
    }

    TEST(BenchmarkManagerTest, RecordsNestedScopesWithTheirDepth)
    {
        auto& manager = BenchmarkManager::Get();
        auto& outer = manager.CreateScope("Manager.Outer");
        auto& inner = manager.CreateScope("Manager.Inner");

        SessionGuard session;
        ASSERT_TRUE(session.Started);
        {
            const auto outerMeasurement = outer.Measure();
            const auto innerMeasurement = inner.Measure();
        }
        const auto& sink = session.Stop();

        const auto outerRecords = sink.RecordsOf(outer.GetInfo());
        const auto innerRecords = sink.RecordsOf(inner.GetInfo());
        ASSERT_EQ(outerRecords.size(), 1U);
        ASSERT_EQ(innerRecords.size(), 1U);
        EXPECT_EQ(outerRecords[0].Depth, 0U);
        EXPECT_EQ(innerRecords[0].Depth, 1U);
        EXPECT_LE(outerRecords[0].Start, innerRecords[0].Start);
        EXPECT_LE(innerRecords[0].End, outerRecords[0].End);
    }

    TEST(BenchmarkManagerTest, MeasureReturnsWhatTheFunctionReturns)
    {
        auto& module = BenchmarkManager::Get().CreateScope("Manager.Returns");
        int value = 1;

        static_assert(std::is_same_v<decltype(module.Measure([] { })), void>);
        static_assert(std::is_same_v<decltype(module.Measure(
                                         [&]() -> int& { return value; })),
                                     int&>);
        static_assert(std::is_same_v<decltype(module.Measure(
                                         [] { return std::string("text"); })),
                                     std::string>);

        SessionGuard session;
        ASSERT_TRUE(session.Started);
        module.Measure([&]() -> int& { return value; }) = 2;
        EXPECT_EQ(value, 2);
        EXPECT_EQ(module.Measure([] { return 3; }), 3);

        EXPECT_EQ(session.Stop().RecordsOf(module.GetInfo()).size(), 2U);
    }

    TEST(BenchmarkManagerTest, ReportsEveryThreadWithItsIdAndName)
    {
        constexpr std::size_t ThreadCount = 3;
        constexpr std::size_t MeasurementsPerThread = 1000;

        auto& manager = BenchmarkManager::Get();
        auto& module = manager.CreateScope("Manager.Threads");

        SessionGuard session;
        ASSERT_TRUE(session.Started);
        std::vector<uint64_t> ids(ThreadCount);
        std::vector<std::string> osNames(ThreadCount);
        {
            std::vector<std::jthread> threads;
            threads.reserve(ThreadCount);
            for (std::size_t t = 0; t < ThreadCount; ++t) {
                threads.emplace_back([&, t] {
                    manager.SetThreadName("Worker " + std::to_string(t));
                    ids[t] = Threading::GetCurrentThreadId();
                    osNames[t] = Threading::GetCurrentThreadName();
                    for (std::size_t i = 0; i < MeasurementsPerThread; ++i) {
                        const auto measurement = module.Measure();
                    }
                });
            }
            // Collect while the threads record, too.
            manager.Collect();
        }
        const auto& sink = session.Stop();

        for (std::size_t t = 0; t < ThreadCount; ++t) {
            const auto name = "Worker " + std::to_string(t);
            EXPECT_EQ(osNames[t], name);

            const auto* thread = sink.FindThread(ids[t]);
            ASSERT_NE(thread, nullptr) << name;
            EXPECT_EQ(thread->Name, name);
            EXPECT_EQ(thread->DroppedRecords, 0U);

            const auto it = sink.Records.find(thread->Index);
            ASSERT_NE(it, sink.Records.end()) << name;
            EXPECT_EQ(it->second.size(), MeasurementsPerThread) << name;
        }
    }

    TEST(BenchmarkManagerTest, ReportsDroppedRecords)
    {
        auto& module = BenchmarkManager::Get().CreateScope("Manager.Dropped");

        SessionGuard session({ .RecordsPerThread = 4 });
        ASSERT_TRUE(session.Started);
        uint64_t id = 0;
        // A new thread, because an existing buffer keeps its size.
        std::thread([&] {
            id = Threading::GetCurrentThreadId();
            for (int i = 0; i < 10; ++i) {
                const auto measurement = module.Measure();
            }
        }).join();
        const auto& sink = session.Stop();

        const auto* thread = sink.FindThread(id);
        ASSERT_NE(thread, nullptr);
        EXPECT_EQ(thread->DroppedRecords, 6U);
        EXPECT_EQ(sink.RecordsOf(module.GetInfo()).size(), 4U);
    }

    TEST(BenchmarkManagerTest, ThreadExitingDuringStopDropsNothing)
    {
        struct ExitDuringStopSink : MemorySink
        {
            void Write(uint32_t threadIndex,
                       std::span<const Record> records) override
            {
                MemorySink::Write(threadIndex, records);
                if (std::this_thread::get_id() == Stopping && !Triggered) {
                    Triggered = true;
                    Release.set_value();
                    Worker.join();
                }
            }

            std::thread::id Stopping;
            bool Triggered = false;
            std::promise<void> Release;
            std::thread Worker;
        };

        auto& manager = BenchmarkManager::Get();
        auto& outer = manager.CreateScope("Manager.ExitDuringStop.Outer");
        auto& inner = manager.CreateScope("Manager.ExitDuringStop.Inner");

        for (int attempt = 0; attempt < 50; ++attempt) {
            const auto sink = std::make_shared<ExitDuringStopSink>();
            sink->Stopping = std::this_thread::get_id();
            ASSERT_TRUE(manager.Start({ .Sink = sink }).has_value());

            uint64_t id = 0;
            std::promise<void> ready;
            auto released = sink->Release.get_future();
            sink->Worker = std::thread([&] {
                id = Threading::GetCurrentThreadId();
                const auto outerMeasurement = outer.Measure();
                {
                    const auto innerMeasurement = inner.Measure();
                }
                ready.set_value();
                released.wait();
            });
            ready.get_future().wait();
            {
                const auto innerMeasurement = inner.Measure();
            }

            EXPECT_TRUE(manager.Stop().has_value());
            if (!sink->Triggered) {
                sink->Release.set_value();
                sink->Worker.join();
                continue;
            }

            const auto* thread = sink->FindThread(id);
            ASSERT_NE(thread, nullptr);
            EXPECT_EQ(thread->DroppedRecords, 0U);
            return;
        }
        GTEST_SKIP() << "The collector always took the records before Stop";
    }

    TEST(BenchmarkManagerTest, IgnoresMeasurementsFromThePreviousSession)
    {
        auto& manager = BenchmarkManager::Get();
        auto& module = manager.CreateScope("Manager.Previous");
        const auto firstSink = std::make_shared<MemorySink>();
        const auto secondSink = std::make_shared<MemorySink>();
        const struct StopOnExit
        {
            ~StopOnExit()
            {
                [[maybe_unused]] const auto stopped =
                    BenchmarkManager::Get().Stop();
            }
        } stopOnExit;

        // Not movable, but optional can construct it in place and end it at
        // any moment.
        std::optional<ScopeMeasurement> measurement;
        ASSERT_TRUE(manager.Start({ .Sink = firstSink }).has_value());
        measurement.emplace(module.GetInfo());
        ASSERT_TRUE(manager.Stop().has_value());

        ASSERT_TRUE(manager.Start({ .Sink = secondSink }).has_value());
        measurement.reset();
        ASSERT_TRUE(manager.Stop().has_value());

        EXPECT_TRUE(firstSink->RecordsOf(module.GetInfo()).empty());
        EXPECT_TRUE(secondSink->RecordsOf(module.GetInfo()).empty());
    }

    TEST(BenchmarkManagerTest, IgnoresCpuTimeFromThePreviousSession)
    {
        auto& manager = BenchmarkManager::Get();
        auto& module = manager.CreateCpuScope("Manager.PreviousCpu");
        const auto firstSink = std::make_shared<MemorySink>();
        const auto secondSink = std::make_shared<MemorySink>();
        const struct StopOnExit
        {
            ~StopOnExit()
            {
                [[maybe_unused]] const auto stopped =
                    BenchmarkManager::Get().Stop();
            }
        } stopOnExit;

        std::optional<CpuScopeMeasurement> measurement;
        ASSERT_TRUE(manager.Start({ .Sink = firstSink }).has_value());
        measurement.emplace(module.GetInfo());
        ASSERT_TRUE(manager.Stop().has_value());

        ASSERT_TRUE(manager.Start({ .Sink = secondSink }).has_value());
        measurement.reset();
        ASSERT_TRUE(manager.Stop().has_value());

        EXPECT_TRUE(firstSink->RecordsOf(module.GetInfo()).empty());
        EXPECT_TRUE(secondSink->RecordsOf(module.GetInfo()).empty());
    }
} // namespace Utils::Benchmark
