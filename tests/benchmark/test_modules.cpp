#include "benchmark_test_helpers.hpp"
#include "utils/benchmark/analysis.hpp"
#include "utils/benchmark/benchmark_manager.hpp"
#include "utils/benchmark/capture.hpp"
#include "utils/threading/thread_usage.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <latch>
#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace Utils::Benchmark
{
    using namespace Testing;
    using namespace std::chrono_literals;

    namespace
    {
        // Runs one session that records into memory.
        class Session
        {
        public:
            explicit Session(std::size_t recordsPerThread = 32'768)
            {
                const auto started = BenchmarkManager::Get().Start(
                    { .Sink = m_sink, .RecordsPerThread = recordsPerThread });
                EXPECT_TRUE(started.has_value());
            }

            ~Session()
            {
                [[maybe_unused]] const auto stopped =
                    BenchmarkManager::Get().Stop();
            }

            Session(const Session&) = delete;
            Session(Session&&) = delete;
            Session& operator=(const Session&) = delete;
            Session& operator=(Session&&) = delete;

            Analysis Stop()
            {
                EXPECT_TRUE(BenchmarkManager::Get().Stop().has_value());
                return Analyze(m_sink->GetCapture());
            }

            [[nodiscard]] const Capture& GetCapture() const
            {
                return m_sink->GetCapture();
            }

        private:
            std::shared_ptr<MemoryCaptureSink> m_sink =
                std::make_shared<MemoryCaptureSink>();
        };

        uint32_t FindModule(const Capture& capture, std::string_view name)
        {
            const auto it =
                std::ranges::find(capture.Modules, name, &CapturedModule::Name);
            return it != capture.Modules.end()
                       ? static_cast<uint32_t>(it - capture.Modules.begin())
                       : NoModule;
        }

        const ScopeStats* FindScope(const Analysis& analysis, uint32_t module)
        {
            const auto it =
                std::ranges::find_if(analysis.Scopes, [&](const auto& scope) {
                    return scope.Module == module && scope.Thread == AllThreads;
                });
            return it != analysis.Scopes.end() ? &*it : nullptr;
        }

        std::string ReadFile(const std::filesystem::path& path)
        {
            std::ifstream file(path);
            std::stringstream content;
            content << file.rdbuf();
            return content.str();
        }

        // Counts records as they arrive, from the collector's thread.
        class CountingSink : public ICaptureSink
        {
        public:
            void Begin(const SessionInfo& /*session*/) override
            { }

            void Write(uint32_t /*threadIndex*/,
                       std::span<const Record> records) override
            {
                Records.fetch_add(records.size());
            }

            void End(const Time::ClockSample& /*end*/,
                     std::span<const ThreadInfo> threads) override
            {
                for (const auto& thread : threads)
                    Dropped += thread.DroppedRecords;
            }

            std::atomic<std::size_t> Records { 0 };
            uint64_t Dropped = 0;
        };

        class ThrowingSink : public ICaptureSink
        {
        public:
            void Begin(const SessionInfo& /*session*/) override
            { }

            void Write(uint32_t /*threadIndex*/,
                       std::span<const Record> /*records*/) override
            {
                throw std::runtime_error("disk full");
            }

            void End(const Time::ClockSample& /*end*/,
                     std::span<const ThreadInfo> /*threads*/) override
            { }
        };
    } // namespace

    TEST(CollectorTest, SleepsLessWhenBuffersFillUp)
    {
        EXPECT_EQ(Detail::GetCollectorSleep(0.0), 10ms);
        EXPECT_EQ(Detail::GetCollectorSleep(0.25), 10ms);
        EXPECT_EQ(Detail::GetCollectorSleep(0.3), 1ms);
    }

    TEST(CollectorTest, EmptiesBuffersWhileTheSessionRuns)
    {
        auto sink = std::make_shared<CountingSink>();
        const auto& scope = BenchmarkManager::Get().CreateScope("Collected");
        constexpr std::size_t Capacity = 4096;
        constexpr std::size_t Batch = 256;
        constexpr std::size_t Batches = 64;

        ASSERT_TRUE(BenchmarkManager::Get()
                        .Start({ .Sink = sink, .RecordsPerThread = Capacity })
                        .has_value());
        const StopOnExit stop;

        std::size_t arrivedBeforeStop = 0;
        std::thread worker([&] {
            // A new thread, so that its buffer has the capacity above.
            for (std::size_t batch = 0; batch < Batches; ++batch) {
                for (std::size_t i = 0; i < Batch; ++i)
                    scope.Measure([] { });
                std::this_thread::sleep_for(5ms);
            }
            arrivedBeforeStop = sink->Records.load();
        });
        worker.join();

        ASSERT_TRUE(BenchmarkManager::Get().Stop().has_value());
        // 4 times the capacity was recorded, so most of it must have been
        // collected while the thread ran.
        EXPECT_GT(arrivedBeforeStop, Capacity);
        EXPECT_EQ(sink->Records.load(), Batch * Batches);
        EXPECT_EQ(sink->Dropped, 0U);
    }

    TEST(BenchmarkManagerOutputTest, WritesTheCaptureAndTheReports)
    {
        const TempDirectory directory;
        const auto output = directory.GetPath() / "run";
        const auto& scope = BenchmarkManager::Get().CreateScope("Written");

        ASSERT_TRUE(
            BenchmarkManager::Get().Start({ .OutputDirectory = output }));
        {
            const StopOnExit stop;
            for (int i = 0; i < 10; ++i)
                scope.Measure([] { });
        }

        for (const auto name :
             { BenchmarkManager::CaptureFileName,
               BenchmarkManager::SummaryFileName, BenchmarkManager::CsvFileName,
               BenchmarkManager::TraceFileName })
            EXPECT_TRUE(std::filesystem::exists(output / name)) << name;

        const auto capture = LoadCapture(output / "capture.ubt");
        ASSERT_TRUE(capture.has_value());
        EXPECT_TRUE(capture->Complete);
        EXPECT_GT(capture->Session.MeasurementCostNs, 0.0);

        EXPECT_NE(ReadFile(output / "summary.txt").find("Written"),
                  std::string::npos);
        EXPECT_NE(ReadFile(output / "stats.csv").find("Written,all"),
                  std::string::npos);
        EXPECT_TRUE(ReadFile(output / "trace.json").starts_with('{'));
    }

    TEST(BenchmarkManagerOutputTest, WritesOnlyTheChosenReports)
    {
        const TempDirectory directory;

        ASSERT_TRUE(BenchmarkManager::Get().Start(
            { .OutputDirectory = directory.GetPath(),
              .Reports = { .Trace = false } }));
        ASSERT_TRUE(BenchmarkManager::Get().Stop());

        EXPECT_TRUE(
            std::filesystem::exists(directory.GetPath() / "summary.txt"));
        EXPECT_TRUE(std::filesystem::exists(directory.GetPath() / "stats.csv"));
        EXPECT_FALSE(
            std::filesystem::exists(directory.GetPath() / "trace.json"));
    }

    TEST(BenchmarkManagerOutputTest, ReportsAnOutputThatCantBeCreated)
    {
        const TempDirectory directory;
        const auto file = directory.GetPath() / "file";
        std::ofstream(file) << "in the way";

        const auto started =
            BenchmarkManager::Get().Start({ .OutputDirectory = file / "run" });
        ASSERT_FALSE(started.has_value());
        EXPECT_EQ(started.error(), EBenchmarkError::CannotCreateOutput);
        EXPECT_FALSE(BenchmarkManager::Get().IsRunning());
    }

    TEST(BenchmarkManagerOutputTest, NeedsAnOutput)
    {
        const auto started = BenchmarkManager::Get().Start({});
        ASSERT_FALSE(started.has_value());
        EXPECT_EQ(started.error(), EBenchmarkError::InvalidSettings);
    }

    TEST(BenchmarkManagerOutputTest, AnswersIsRunningWhileStopWrites)
    {
        // Blocks Stop in End until the test thread got an answer.
        class SlowSink : public ICaptureSink
        {
        public:
            void Begin(const SessionInfo& /*session*/) override
            { }
            void Write(uint32_t /*threadIndex*/,
                       std::span<const Record> /*records*/) override
            { }
            void End(const Time::ClockSample& /*end*/,
                     std::span<const ThreadInfo> /*threads*/) override
            {
                InEnd.count_down();
                Answered.wait();
            }

            std::latch InEnd { 1 };
            std::latch Answered { 1 };
        };

        const auto sink = std::make_shared<SlowSink>();
        ASSERT_TRUE(BenchmarkManager::Get().Start({ .Sink = sink }));

        std::thread stopper(
            [] { EXPECT_TRUE(BenchmarkManager::Get().Stop().has_value()); });
        sink->InEnd.wait();
        EXPECT_FALSE(BenchmarkManager::Get().IsRunning());
        sink->Answered.count_down();
        stopper.join();
    }

    TEST(BenchmarkManagerOutputTest, ReportsAFailingSink)
    {
        const auto& scope = BenchmarkManager::Get().CreateScope("Thrown");

        ASSERT_TRUE(BenchmarkManager::Get().Start(
            { .Sink = std::make_shared<ThrowingSink>() }));
        scope.Measure([] { });

        const auto stopped = BenchmarkManager::Get().Stop();
        ASSERT_FALSE(stopped.has_value());
        EXPECT_EQ(stopped.error(), EBenchmarkError::WriteFailed);
        EXPECT_FALSE(BenchmarkManager::Get().IsRunning());
    }

    TEST(ModulesTest, ReturnTheSameModuleForTheSameName)
    {
        auto& manager = BenchmarkManager::Get();

        EXPECT_EQ(&manager.CreateScope("Same"), &manager.CreateScope("Same"));
        EXPECT_NE(&manager.CreateScope("Same"), &manager.CreateScope("Other"));
        EXPECT_EQ(&manager.CreateCpuScope("Same"),
                  &manager.CreateCpuScope("Same"));
        EXPECT_EQ(&manager.CreateMutex("Same"), &manager.CreateMutex("Same"));
        EXPECT_EQ(&manager.CreateCounter("Same"),
                  &manager.CreateCounter("Same"));
        EXPECT_EQ(&manager.CreateFlow("Same"), &manager.CreateFlow("Same"));
    }

    TEST(MutexBenchmarkTest, FindsWhoHeldTheMutex)
    {
        const auto& mutexModule = BenchmarkManager::Get().CreateMutex("Lock");
        const auto& holderScope = BenchmarkManager::Get().CreateScope("Holds");
        std::mutex mutex;
        std::latch locked(1);

        Session session;
        std::thread holder([&] {
            holderScope.Measure([&] {
                const auto lock = mutexModule.Lock(mutex);
                locked.count_down();
                std::this_thread::sleep_for(20ms);
            });
        });

        locked.wait();
        {
            const auto lock = mutexModule.Lock(mutex);
        }
        holder.join();

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Locks.size(), 1U);
        const auto& lock = analysis.Locks[0];
        EXPECT_EQ(lock.Hold.Count, 2U);
        EXPECT_EQ(lock.Wait.Count, 1U);
        EXPECT_GT(lock.Wait.TotalNs, 5e6);

        ASSERT_EQ(lock.Blockers.size(), 1U);
        EXPECT_EQ(lock.Blockers[0].HoldingScope,
                  FindModule(session.GetCapture(), "Holds"));
        EXPECT_NE(lock.Blockers[0].HoldingThread,
                  lock.Blockers[0].WaitingThread);
    }

    TEST(MutexBenchmarkTest, RecordsNoWaitWithoutContention)
    {
        const auto& mutexModule = BenchmarkManager::Get().CreateMutex("Free");
        std::mutex mutex;

        Session session;
        for (int i = 0; i < 100; ++i)
            const auto lock = mutexModule.Lock(mutex);

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Locks.size(), 1U);
        EXPECT_EQ(analysis.Locks[0].Hold.Count, 100U);
        EXPECT_EQ(analysis.Locks[0].Wait.Count, 0U);
    }

    TEST(MutexBenchmarkTest, SeparatesConditionWaitsFromHolds)
    {
        const auto& mutexModule =
            BenchmarkManager::Get().CreateMutex("Condition");
        std::mutex mutex;
        std::condition_variable condition;
        bool ready = false;

        Session session;
        std::thread notifier([&] {
            std::this_thread::sleep_for(20ms);
            {
                const std::scoped_lock<std::mutex> lock(mutex);
                ready = true;
            }
            condition.notify_one();
        });

        {
            auto lock = mutexModule.Lock(mutex);
            lock.Wait(condition, [&] { return ready; });
            EXPECT_FALSE(lock.WaitFor(condition, 1ms, [] { return false; }));
        }
        notifier.join();

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Locks.size(), 1U);
        const auto& lock = analysis.Locks[0];
        EXPECT_EQ(lock.ConditionWait.Count, 2U);
        EXPECT_GT(lock.ConditionWait.TotalNs, 10e6);
        // Waiting releases the mutex, so it isn't counted as held.
        EXPECT_EQ(lock.Hold.Count, 3U);
        EXPECT_LT(lock.Hold.TotalNs, 10e6);
    }

    TEST(MutexBenchmarkTest, RejectsWrongUseLikeUniqueLock)
    {
        const auto& mutexModule = BenchmarkManager::Get().CreateMutex("Misuse");
        std::mutex mutex;

        auto lock = mutexModule.Lock(mutex);
        EXPECT_THROW(lock.Lock(), std::system_error);
        lock.Unlock();
        EXPECT_FALSE(lock.OwnsLock());
        EXPECT_THROW(lock.Unlock(), std::system_error);

        // The mutex is free: no double unlock happened.
        EXPECT_TRUE(mutex.try_lock());
        mutex.unlock();
    }

    TEST(MutexBenchmarkTest, RejectsAConditionWaitWithoutTheMutex)
    {
        const auto& mutexModule =
            BenchmarkManager::Get().CreateMutex("WaitMisuse");
        std::mutex mutex;
        std::condition_variable condition;

        auto lock = mutexModule.Lock(mutex);
        lock.Unlock();
        EXPECT_THROW(lock.Wait(condition, [] { return true; }),
                     std::system_error);
        EXPECT_THROW(lock.WaitFor(condition, 1ms, [] { return true; }),
                     std::system_error);
        EXPECT_FALSE(lock.OwnsLock());

        EXPECT_TRUE(mutex.try_lock());
        mutex.unlock();
    }

    TEST(MutexBenchmarkTest, RecordsAConditionWaitThatThrows)
    {
        const auto& mutexModule =
            BenchmarkManager::Get().CreateMutex("Throwing");
        std::mutex mutex;
        std::condition_variable condition;

        Session session;
        {
            auto lock = mutexModule.Lock(mutex);
            std::this_thread::sleep_for(5ms);
            EXPECT_THROW(lock.Wait(condition,
                                   []() -> bool {
                                       throw std::runtime_error("predicate");
                                   }),
                         std::runtime_error);
            EXPECT_TRUE(lock.OwnsLock());
        }

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Locks.size(), 1U);
        const auto& lock = analysis.Locks[0];
        EXPECT_EQ(lock.ConditionWait.Count, 1U);
        // One hold before the wait, one after: they must not overlap, so the
        // second one can't contain the 5 ms of the first.
        EXPECT_EQ(lock.Hold.Count, 2U);
        EXPECT_LT(lock.Hold.MinNs, 4e6);
    }

    TEST(MutexBenchmarkTest, RecordsSharedHolds)
    {
        const auto& mutexModule = BenchmarkManager::Get().CreateMutex("Shared");
        std::shared_mutex mutex;

        Session session;
        {
            const auto first = mutexModule.LockShared(mutex);
            const auto second = mutexModule.LockShared(mutex);
        }
        {
            const auto lock = mutexModule.Lock(mutex);
        }

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Locks.size(), 1U);
        EXPECT_EQ(analysis.Locks[0].SharedHold.Count, 2U);
        EXPECT_EQ(analysis.Locks[0].Hold.Count, 1U);
    }

    TEST(FlowBenchmarkTest, LinksSendToReceiveOnAnotherThread)
    {
        const auto& flow = BenchmarkManager::Get().CreateFlow("Handover");
        EXPECT_EQ(flow.Send(), 0U);

        Session session;
        const uint32_t id = flow.Send();
        EXPECT_NE(id, 0U);
        std::thread receiver([&] {
            std::this_thread::sleep_for(5ms);
            flow.Receive(id);
        });
        receiver.join();

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Flows.size(), 1U);
        EXPECT_EQ(analysis.Flows[0].Sent, 1U);
        EXPECT_EQ(analysis.Flows[0].Latency.Count, 1U);
        EXPECT_EQ(analysis.Flows[0].OtherThread, 1U);
        EXPECT_GT(analysis.Flows[0].Latency.TotalNs, 4e6);
    }

    TEST(CounterBenchmarkTest, RecordsValues)
    {
        const auto& counter = BenchmarkManager::Get().CreateCounter("Value");

        Session session;
        for (const double value : { 4.0, 1.0, 7.0 })
            counter.Set(value);

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Counters.size(), 1U);
        EXPECT_EQ(analysis.Counters[0].Count, 3U);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Min, 1.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Max, 7.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Last, 7.0);
    }

    TEST(FrameTest, MeasuresTheTimeBetweenMarks)
    {
        Session session;
        for (int i = 0; i < 4; ++i) {
            BenchmarkManager::Get().MarkFrame();
            std::this_thread::sleep_for(2ms);
        }

        const auto analysis = session.Stop();
        ASSERT_EQ(analysis.Frames.size(), 1U);
        EXPECT_EQ(analysis.Frames[0].Frames.Count, 3U);
        EXPECT_GT(analysis.Frames[0].Frames.MinNs, 1.5e6);
    }

    TEST(CpuTimeTest, SeparatesWorkFromSleep)
    {
        const auto& sleeping =
            BenchmarkManager::Get().CreateCpuScope("Sleeping");
        const auto& working = BenchmarkManager::Get().CreateCpuScope("Working");

        Session session;
        sleeping.Measure([] { std::this_thread::sleep_for(30ms); });
        // Until the thread ran 40 ms: on a busy machine, it may wait for a
        // CPU for much longer.
        working.Measure([] {
            const auto end = Threading::GetCurrentThreadCpuTime() + 40ms;
            while (Threading::GetCurrentThreadCpuTime() < end) {
            }
        });

        const auto analysis = session.Stop();
        const auto& capture = session.GetCapture();
        const auto* sleep =
            FindScope(analysis, FindModule(capture, "Sleeping"));
        const auto* work = FindScope(analysis, FindModule(capture, "Working"));
        ASSERT_NE(sleep, nullptr);
        ASSERT_NE(work, nullptr);

        EXPECT_EQ(sleep->CpuMeasured, 1U);
        EXPECT_GT(sleep->OffCpuNs, 20e6);
        EXPECT_GT(work->CpuNs, 30e6);
#ifdef __linux__
        EXPECT_GE(sleep->VoluntarySwitches, 1U);
#endif
    }
} // namespace Utils::Benchmark
