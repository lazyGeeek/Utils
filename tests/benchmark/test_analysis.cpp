#include "benchmark_test_helpers.hpp"
#include "utils/benchmark/analysis.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Utils::Benchmark
{
    using namespace Testing;

    namespace
    {
        const ScopeStats* FindScope(const Analysis& analysis, uint32_t module,
                                    uint32_t thread = AllThreads)
        {
            const auto it =
                std::ranges::find_if(analysis.Scopes, [&](const auto& scope) {
                    return scope.Module == module && scope.Thread == thread;
                });
            return it != analysis.Scopes.end() ? &*it : nullptr;
        }

        const CallNode* FindChild(const Analysis& analysis,
                                  const CallNode& parent, uint32_t module)
        {
            for (const uint32_t child : parent.Children) {
                if (analysis.CallTree[child].Module == module)
                    return &analysis.CallTree[child];
            }
            return nullptr;
        }

    } // namespace

    TEST(HistogramTest, IsExactForSmallValues)
    {
        Histogram histogram;
        for (int value = 1; value <= 20; ++value)
            histogram.Add(value);

        EXPECT_EQ(histogram.GetCount(), 20U);
        EXPECT_DOUBLE_EQ(histogram.GetTotal(), 210.0);
        EXPECT_DOUBLE_EQ(histogram.GetMin(), 1.0);
        EXPECT_DOUBLE_EQ(histogram.GetMax(), 20.0);
        EXPECT_DOUBLE_EQ(histogram.GetPercentile(0.5), 10.0);
        EXPECT_DOUBLE_EQ(histogram.GetPercentile(1.0), 20.0);
    }

    TEST(HistogramTest, IsEmptyWithoutValues)
    {
        const Histogram histogram;
        EXPECT_EQ(histogram.GetCount(), 0U);
        EXPECT_DOUBLE_EQ(histogram.GetMin(), 0.0);
        EXPECT_DOUBLE_EQ(histogram.GetPercentile(0.99), 0.0);
    }

    TEST(HistogramTest, KeepsPercentilesWithinTwoPercent)
    {
        Histogram histogram;
        std::vector<double> values;
        for (int i = 0; i < 20'000; ++i) {
            const double value = 1000.0 * std::pow(1.0007, i);
            values.push_back(value);
            histogram.Add(value);
        }
        std::ranges::sort(values);

        for (const double percentile : { 0.5, 0.9, 0.95, 0.99, 0.999 }) {
            const auto rank = static_cast<std::size_t>(
                std::ceil(percentile * static_cast<double>(values.size())));
            const double expected = values[rank - 1];
            EXPECT_NEAR(histogram.GetPercentile(percentile), expected,
                        expected * 0.02)
                << percentile;
        }
    }

    TEST(HistogramTest, LastPercentileIsTheMaximum)
    {
        Histogram histogram;
        histogram.Add(1000);
        histogram.Add(1001);

        EXPECT_DOUBLE_EQ(histogram.GetPercentile(1.0), 1001.0);
    }

    TEST(HistogramTest, ExactBucketsAreNotShifted)
    {
        // 32 to 63 have a bucket each, like the smaller values.
        Histogram histogram;
        histogram.Add(40);
        histogram.Add(41);

        EXPECT_DOUBLE_EQ(histogram.GetPercentile(0.5), 40.0);
    }

    TEST(HistogramTest, MergesCountsAndLimits)
    {
        Histogram a;
        Histogram b;
        a.Add(5);
        a.Add(1000);
        b.Add(2);
        b.Add(1'000'000);
        a.Merge(b);

        EXPECT_EQ(a.GetCount(), 4U);
        EXPECT_DOUBLE_EQ(a.GetMin(), 2.0);
        EXPECT_DOUBLE_EQ(a.GetMax(), 1'000'000.0);
        EXPECT_DOUBLE_EQ(a.GetTotal(), 1'001'007.0);
    }

    TEST(AnalysisTest, SplitsInclusiveTimeIntoSelfCalleesAndWaits)
    {
        auto capture = MakeCapture(1000);
        const auto a = AddModule(capture, "A");
        const auto b = AddModule(capture, "B");
        const auto mutex = AddModule(capture, "Mutex", EModuleKind::Mutex);

        // A [10, 100] calls B [20, 50], waits for a mutex [60, 70] and for a
        // condition [75, 80].
        AddThread(capture, 1, "Main",
                  { { .Module = b, .Start = 20, .End = 50, .Depth = 1 },
                    { .Kind = ERecordKind::LockWait,
                      .Module = mutex,
                      .Start = 60,
                      .End = 70,
                      .Depth = 1 },
                    { .Kind = ERecordKind::ConditionWait,
                      .Module = mutex,
                      .Start = 75,
                      .End = 80,
                      .Depth = 1 },
                    { .Module = a, .Start = 10, .End = 100, .Depth = 0 } });

        const auto analysis = Analyze(capture);
        const auto* scopeA = FindScope(analysis, a);
        const auto* scopeB = FindScope(analysis, b);
        ASSERT_NE(scopeA, nullptr);
        ASSERT_NE(scopeB, nullptr);

        EXPECT_DOUBLE_EQ(scopeA->Inclusive.TotalNs, 90.0);
        EXPECT_DOUBLE_EQ(scopeA->SelfNs, 90.0 - 30.0 - 10.0 - 5.0);
        EXPECT_DOUBLE_EQ(scopeA->BlockedNs, 10.0);
        EXPECT_DOUBLE_EQ(scopeA->WaitingNs, 5.0);
        EXPECT_DOUBLE_EQ(scopeB->SelfNs, 30.0);
        EXPECT_DOUBLE_EQ(analysis.TopLevelNs, 90.0);
        EXPECT_DOUBLE_EQ(analysis.DurationNs, 1000.0);
        EXPECT_EQ(analysis.Records, 4U);

        // The scopes are sorted by self time.
        EXPECT_EQ(analysis.Scopes.front().Module, a);
    }

    TEST(AnalysisTest, BuildsTheCallTreeByPath)
    {
        auto capture = MakeCapture(1000);
        const auto a = AddModule(capture, "A");
        const auto b = AddModule(capture, "B");
        const auto c = AddModule(capture, "C");

        // Thread 1: A calls B twice. Thread 2: C calls B.
        AddThread(capture, 1, "One",
                  { { .Module = b, .Start = 1, .End = 3, .Depth = 1 },
                    { .Module = b, .Start = 4, .End = 8, .Depth = 1 },
                    { .Module = a, .Start = 0, .End = 10, .Depth = 0 } });
        AddThread(capture, 2, "Two",
                  { { .Module = b, .Start = 2, .End = 7, .Depth = 1 },
                    { .Module = c, .Start = 0, .End = 9, .Depth = 0 } });

        const auto analysis = Analyze(capture);
        const auto* nodeA = FindChild(analysis, analysis.CallTree[0], a);
        const auto* nodeC = FindChild(analysis, analysis.CallTree[0], c);
        ASSERT_NE(nodeA, nullptr);
        ASSERT_NE(nodeC, nullptr);
        EXPECT_EQ(FindChild(analysis, analysis.CallTree[0], b), nullptr);

        const auto* underA = FindChild(analysis, *nodeA, b);
        const auto* underC = FindChild(analysis, *nodeC, b);
        ASSERT_NE(underA, nullptr);
        ASSERT_NE(underC, nullptr);
        EXPECT_EQ(underA->Count, 2U);
        EXPECT_DOUBLE_EQ(underA->TotalNs, 6.0);
        EXPECT_EQ(underC->Count, 1U);
        EXPECT_DOUBLE_EQ(nodeA->SelfNs, 4.0);

        // B on all threads, and on each one.
        EXPECT_EQ(FindScope(analysis, b)->Inclusive.Count, 3U);
        EXPECT_EQ(FindScope(analysis, b, 0)->Inclusive.Count, 2U);
        EXPECT_EQ(FindScope(analysis, b, 1)->Inclusive.Count, 1U);
    }

    TEST(AnalysisTest, FindsTheCallerWhenTimestampsAreEqual)
    {
        auto capture = MakeCapture(100);
        const auto before = AddModule(capture, "Before");
        const auto outer = AddModule(capture, "Outer");
        const auto inner = AddModule(capture, "Inner");
        const auto next = AddModule(capture, "Next");

        AddThread(capture, 1, "Main",
                  { { .Module = before, .Start = 5, .End = 5, .Depth = 0 },
                    { .Module = inner, .Start = 5, .End = 5, .Depth = 1 },
                    { .Module = outer, .Start = 5, .End = 10, .Depth = 0 },
                    { .Module = next, .Start = 10, .End = 20, .Depth = 0 } });

        const auto analysis = Analyze(capture);
        const auto& root = analysis.CallTree[0];
        const auto* nodeOuter = FindChild(analysis, root, outer);
        ASSERT_NE(nodeOuter, nullptr);
        EXPECT_NE(FindChild(analysis, *nodeOuter, inner), nullptr);
        EXPECT_EQ(FindChild(analysis, *nodeOuter, before), nullptr);
        EXPECT_NE(FindChild(analysis, root, before), nullptr);
        EXPECT_NE(FindChild(analysis, root, next), nullptr);
        EXPECT_EQ(FindChild(analysis, root, inner), nullptr);
    }

    TEST(AnalysisTest, ComputesPercentilesOfEachModule)
    {
        auto capture = MakeCapture(100'000'000);
        const auto module = AddModule(capture, "Work");

        std::vector<TestRecord> records;
        uint64_t time = 0;
        for (uint64_t micros = 1; micros <= 100; ++micros) {
            records.push_back({ .Module = module,
                                .Start = time,
                                .End = time + micros * 1000 });
            time += micros * 1000;
        }
        AddThread(capture, 1, "Main", records);

        const auto analysis = Analyze(capture);
        const auto* scope = FindScope(analysis, module);
        ASSERT_NE(scope, nullptr);
        EXPECT_EQ(scope->Inclusive.Count, 100U);
        EXPECT_NEAR(scope->Inclusive.P50Ns, 50'000.0, 50'000.0 * 0.02);
        EXPECT_NEAR(scope->Inclusive.P99Ns, 99'000.0, 99'000.0 * 0.02);
        EXPECT_DOUBLE_EQ(scope->Inclusive.MinNs, 1000.0);
        EXPECT_DOUBLE_EQ(scope->Inclusive.MaxNs, 100'000.0);
        EXPECT_DOUBLE_EQ(scope->Inclusive.GetMeanNs(), 50'500.0);
    }

    TEST(AnalysisTest, NamesTheThreadAndScopeThatHeldTheMutex)
    {
        auto capture = MakeCapture(1000);
        const auto holder = AddModule(capture, "Holder");
        const auto mutex = AddModule(capture, "Mutex", EModuleKind::Mutex);

        AddThread(capture, 1, "One",
                  { { .Kind = ERecordKind::LockHold,
                      .Module = mutex,
                      .Start = 0,
                      .End = 100 },
                    { .Module = holder, .Start = 0, .End = 200 } });
        AddThread(capture, 2, "Two",
                  { { .Kind = ERecordKind::LockWait,
                      .Module = mutex,
                      .Start = 10,
                      .End = 105 },
                    { .Kind = ERecordKind::LockHold,
                      .Module = mutex,
                      .Start = 105,
                      .End = 110 } });

        const auto analysis = Analyze(capture);
        ASSERT_EQ(analysis.Locks.size(), 1U);
        const auto& lock = analysis.Locks[0];
        EXPECT_EQ(lock.Hold.Count, 2U);
        EXPECT_EQ(lock.Wait.Count, 1U);
        EXPECT_DOUBLE_EQ(lock.Wait.TotalNs, 95.0);

        ASSERT_EQ(lock.Blockers.size(), 1U);
        EXPECT_EQ(lock.Blockers[0].WaitingThread, 1U);
        EXPECT_EQ(lock.Blockers[0].HoldingThread, 0U);
        EXPECT_EQ(lock.Blockers[0].HoldingScope, holder);
        EXPECT_DOUBLE_EQ(lock.Blockers[0].WaitNs, 95.0);
    }

    TEST(AnalysisTest, MeasuresFlowsFromSendToReceive)
    {
        auto capture = MakeCapture(1000);
        const auto flow = AddModule(capture, "Tasks", EModuleKind::Flow);

        AddThread(capture, 1, "Producer",
                  { { .Kind = ERecordKind::FlowSend,
                      .Module = flow,
                      .Start = 100,
                      .End = 100,
                      .Id = 1 },
                    { .Kind = ERecordKind::FlowSend,
                      .Module = flow,
                      .Start = 200,
                      .End = 200,
                      .Id = 2 } });
        AddThread(capture, 2, "Consumer",
                  { { .Kind = ERecordKind::FlowReceive,
                      .Module = flow,
                      .Start = 350,
                      .End = 350,
                      .Id = 1 },
                    // Never sent in this session: ignored.
                    { .Kind = ERecordKind::FlowReceive,
                      .Module = flow,
                      .Start = 400,
                      .End = 400,
                      .Id = 7 } });

        const auto analysis = Analyze(capture);
        ASSERT_EQ(analysis.Flows.size(), 1U);
        EXPECT_EQ(analysis.Flows[0].Sent, 2U);
        EXPECT_EQ(analysis.Flows[0].Latency.Count, 1U);
        EXPECT_DOUBLE_EQ(analysis.Flows[0].Latency.TotalNs, 250.0);
        EXPECT_EQ(analysis.Flows[0].OtherThread, 1U);
    }

    TEST(AnalysisTest, SummarizesCountersInTimeOrder)
    {
        auto capture = MakeCapture(1000);
        const auto counter = AddModule(capture, "Count", EModuleKind::Counter);
        const auto value = [&](uint64_t time, double number) {
            return TestRecord { .Kind = ERecordKind::Counter,
                                .Module = counter,
                                .Start = time,
                                .End = std::bit_cast<uint64_t>(number) };
        };

        AddThread(capture, 1, "One", { value(10, 3.0), value(30, 2.0) });
        AddThread(capture, 2, "Two", { value(20, 1.0) });

        const auto analysis = Analyze(capture);
        ASSERT_EQ(analysis.Counters.size(), 1U);
        EXPECT_EQ(analysis.Counters[0].Count, 3U);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Min, 1.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Max, 3.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Mean, 2.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Last, 2.0);
    }

    TEST(AnalysisTest, MeasuresFramesBetweenMarks)
    {
        auto capture = MakeCapture(1000);
        const auto frame = AddModule(capture, "Frame", EModuleKind::Frame);
        std::vector<TestRecord> marks;
        for (const uint64_t time : { 0U, 10U, 30U, 60U })
            marks.push_back({ .Kind = ERecordKind::Frame,
                              .Module = frame,
                              .Start = time,
                              .End = time });
        AddThread(capture, 1, "Main", marks);

        const auto analysis = Analyze(capture);
        ASSERT_EQ(analysis.Frames.size(), 1U);
        const auto& frames = analysis.Frames[0];
        EXPECT_EQ(frames.Frames.Count, 3U);
        EXPECT_DOUBLE_EQ(frames.Frames.TotalNs, 60.0);
        ASSERT_EQ(frames.Slowest.size(), 3U);
        EXPECT_DOUBLE_EQ(frames.Slowest[0].DurationNs, 30.0);
        EXPECT_DOUBLE_EQ(frames.Slowest[0].StartNs, 30.0);
    }

    TEST(AnalysisTest, SeparatesTimeOnAndOffTheCpu)
    {
        auto capture = MakeCapture(10'000);
        const auto module = AddModule(capture, "Load");

        AddThread(capture, 1, "Main",
                  { { .Kind = ERecordKind::CpuTime,
                      .Module = module,
                      .Start = 5000,
                      .End = 5400 },
                    { .Kind = ERecordKind::ContextSwitches,
                      .Module = module,
                      .Start = 2,
                      .End = 1 },
                    { .Module = module, .Start = 0, .End = 1000 } });

        const auto analysis = Analyze(capture);
        const auto* scope = FindScope(analysis, module);
        ASSERT_NE(scope, nullptr);
        EXPECT_EQ(scope->CpuMeasured, 1U);
        EXPECT_DOUBLE_EQ(scope->CpuNs, 400.0);
        EXPECT_DOUBLE_EQ(scope->OffCpuNs, 600.0);
        EXPECT_EQ(scope->VoluntarySwitches, 2U);
        EXPECT_EQ(scope->InvoluntarySwitches, 1U);
    }

    TEST(AnalysisTest, NeverShowsMoreCpuTimeThanWallTime)
    {
        auto capture = MakeCapture(10'000);
        const auto module = AddModule(capture, "Busy");

        AddThread(capture, 1, "Main",
                  { { .Kind = ERecordKind::CpuTime,
                      .Module = module,
                      .Start = 5000,
                      .End = 6100 },
                    { .Module = module, .Start = 0, .End = 1000 } });

        const auto analysis = Analyze(capture);
        const auto* scope = FindScope(analysis, module);
        ASSERT_NE(scope, nullptr);
        EXPECT_DOUBLE_EQ(scope->CpuNs, 1000.0);
        EXPECT_DOUBLE_EQ(scope->OffCpuNs, 0.0);
    }

    TEST(AnalysisTest, EstimatesTheCostOfMeasuring)
    {
        auto capture = MakeCapture(1000);
        capture.Session.MeasurementCostNs = 10.0;
        const auto module = AddModule(capture, "Work");
        AddThread(capture, 1, "Main",
                  { { .Module = module, .Start = 0, .End = 100 },
                    { .Module = module, .Start = 100, .End = 200 },
                    { .Module = module, .Start = 200, .End = 300 } });

        const auto analysis = Analyze(capture);
        EXPECT_EQ(analysis.Measurements, 3U);
        EXPECT_DOUBLE_EQ(analysis.OverheadNs, 30.0);
        EXPECT_DOUBLE_EQ(analysis.TopLevelNs, 300.0);
    }

    TEST(AnalysisTest, CountsTheHigherCostOfCpuScopes)
    {
        auto capture = MakeCapture(100'000);
        capture.Session.MeasurementCostNs = 10.0;
        capture.Session.CpuMeasurementCostNs = 2000.0;
        const auto module = AddModule(capture, "Load");
        AddThread(capture, 1, "Main",
                  { { .Kind = ERecordKind::CpuTime,
                      .Module = module,
                      .Start = 0,
                      .End = 5000 },
                    { .Module = module, .Start = 0, .End = 10'000 },
                    { .Module = module, .Start = 20'000, .End = 30'000 } });

        const auto analysis = Analyze(capture);
        EXPECT_EQ(analysis.Measurements, 2U);
        EXPECT_EQ(analysis.CpuMeasurements, 1U);
        EXPECT_DOUBLE_EQ(analysis.OverheadNs, 2 * 10.0 + 2000.0);
    }
} // namespace Utils::Benchmark
