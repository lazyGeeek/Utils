#include "benchmark_test_helpers.hpp"
#include "utils/benchmark/analysis.hpp"
#include "utils/benchmark/capture.hpp"
#include "utils/benchmark/reports.hpp"
#include <gtest/gtest.h>

#include <bit>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace Utils::Benchmark
{
    using namespace Testing;

    namespace
    {
        ModuleInfo MakeModule(std::string name, EModuleKind kind)
        {
            return { .Name = std::move(name),
                     .Location = std::source_location::current(),
                     .Kind = kind };
        }

        SessionInfo MakeSession()
        {
            return { .Start = Time::ClockSample::Take(),
                     .MeasurementCostNs = 12.5,
                     .CpuMeasurementCostNs = 1500.0,
                     .InvariantClock = true,
                     .HypervisorPresent = true,
                     .OptimizedLibrary = false };
        }

        void Truncate(const std::filesystem::path& path, std::uintmax_t bytes)
        {
            std::filesystem::resize_file(
                path, std::filesystem::file_size(path) - bytes);
        }
    } // namespace

    TEST(CaptureFileTest, LoadsWhatWasWritten)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "capture.ubt";
        const auto scope =
            MakeModule("Scope, with \"quotes\"", EModuleKind::Scope);
        const auto counter = MakeModule("Counter", EModuleKind::Counter);
        const auto session = MakeSession();
        const uint64_t start = session.Start.Ticks;

        const std::vector<Record> first {
            { .Start = start + 1,
              .End = start + 5,
              .Module = &scope,
              .Id = 7,
              .Depth = 3 },
            { .Start = start + 6,
              .End = std::bit_cast<uint64_t>(2.5),
              .Module = &counter,
              .Kind = ERecordKind::Counter },
        };
        const std::vector<Record> second {
            { .Start = start + 2, .End = start + 9, .Module = &scope }
        };
        const std::vector<ThreadInfo> threads {
            { .Index = 0, .Id = 11, .Name = "Main", .DroppedRecords = 0 },
            { .Index = 1, .Id = 22, .Name = "Worker", .DroppedRecords = 4 },
        };

        {
            CaptureFileSink sink(path);
            ASSERT_TRUE(sink.IsOpen());
            sink.Begin(session);
            sink.Write(0, first);
            sink.Write(1, second);
            sink.End(Time::ClockSample::Take(), threads);
            EXPECT_FALSE(sink.HasFailed());
        }

        const auto capture = LoadCapture(path);
        ASSERT_TRUE(capture.has_value());
        EXPECT_TRUE(capture->Complete);
        EXPECT_EQ(capture->Session.Start.Ticks, start);
        EXPECT_DOUBLE_EQ(capture->Session.MeasurementCostNs, 12.5);
        EXPECT_DOUBLE_EQ(capture->Session.CpuMeasurementCostNs, 1500.0);
        EXPECT_TRUE(capture->Session.HypervisorPresent);
        EXPECT_FALSE(capture->Session.OptimizedLibrary);

        ASSERT_EQ(capture->Modules.size(), 2U);
        EXPECT_EQ(capture->Modules[0].Name, scope.Name);
        EXPECT_EQ(capture->Modules[0].Line, scope.Location.line());
        EXPECT_EQ(capture->Modules[1].Kind, EModuleKind::Counter);

        ASSERT_EQ(capture->Threads.size(), 2U);
        EXPECT_EQ(capture->Threads[1].Info.Name, "Worker");
        EXPECT_EQ(capture->Threads[1].Info.DroppedRecords, 4U);

        const auto& records = capture->Threads[0].Records;
        ASSERT_EQ(records.size(), 2U);
        EXPECT_EQ(records[0].Start, start + 1);
        EXPECT_EQ(records[0].Id, 7U);
        EXPECT_EQ(records[0].Depth, 3U);
        EXPECT_EQ(records[1].Module, 1U);
        EXPECT_EQ(std::bit_cast<double>(records[1].End), 2.5);
        EXPECT_EQ(capture->Threads[1].Records.size(), 1U);
    }

    TEST(CaptureFileTest, LoadsAnUnfinishedFileUpToTheLastCompleteBlock)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "capture.ubt";
        const auto scope = MakeModule("Scope", EModuleKind::Scope);
        const auto session = MakeSession();
        const Record record { .Start = session.Start.Ticks + 1,
                              .End = session.Start.Ticks + 2,
                              .Module = &scope };

        {
            CaptureFileSink sink(path);
            sink.Begin(session);
            sink.Write(0, std::span(&record, 1));
            std::this_thread::sleep_for(std::chrono::milliseconds { 120 });
            sink.Write(0, std::span(&record, 1));
            sink.Write(0, std::span(&record, 1));
        }

        Truncate(path, 10);

        const auto capture = LoadCapture(path);
        ASSERT_TRUE(capture.has_value());
        EXPECT_FALSE(capture->Complete);
        ASSERT_EQ(capture->Threads.size(), 1U);
        EXPECT_EQ(capture->Threads[0].Records.size(), 2U);
        EXPECT_GT(capture->End.Ticks, session.Start.Ticks);
    }

    TEST(CaptureFileTest, NeedsTwoClockSamples)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "capture.ubt";
        {
            CaptureFileSink sink(path);
            sink.Begin(MakeSession());
        }

        EXPECT_EQ(LoadCapture(path).error(), ECaptureError::TooShort);
    }

    TEST(CaptureFileTest, RejectsOtherFiles)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "other.txt";
        std::ofstream(path) << "This is not a capture file.";

        EXPECT_EQ(LoadCapture(path).error(), ECaptureError::NotACapture);
        EXPECT_EQ(LoadCapture(directory.GetPath() / "missing.ubt").error(),
                  ECaptureError::CannotOpen);
    }

    TEST(CaptureFileTest, RejectsNewerVersions)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "capture.ubt";
        {
            CaptureFileSink sink(path);
            sink.Begin(MakeSession());
            sink.End(Time::ClockSample::Take(), {});
        }

        // NOLINTNEXTLINE(bugprone-signed-bitwise): openmode is int on MSVC.
        const auto mode = std::ios::in | std::ios::out | std::ios::binary;
        std::fstream file(path, mode);
        file.seekp(8);
        file.put('\x7F');
        file.close();

        EXPECT_EQ(LoadCapture(path).error(), ECaptureError::UnsupportedVersion);
    }

    TEST(CaptureFileTest, StopsAtADamagedIndex)
    {
        const TempDirectory directory;
        const auto path = directory.GetPath() / "capture.ubt";
        const auto scope = MakeModule("Scope", EModuleKind::Scope);
        const auto session = MakeSession();
        const Record record { .Start = session.Start.Ticks,
                              .End = session.Start.Ticks + 1,
                              .Module = &scope };
        {
            CaptureFileSink sink(path);
            sink.Begin(session);
            // A thread index that was never given: the file is damaged.
            sink.Write(5, std::span(&record, 1));
            sink.End(Time::ClockSample::Take(), {});
        }

        // Without the damaged block, End and its clock sample are lost too.
        EXPECT_EQ(LoadCapture(path).error(), ECaptureError::TooShort);
    }

    TEST(MemoryCaptureSinkTest, KeepsTheSession)
    {
        const auto scope = MakeModule("Scope", EModuleKind::Scope);
        const auto session = MakeSession();
        const Record record { .Start = session.Start.Ticks,
                              .End = session.Start.Ticks + 1,
                              .Module = &scope };
        const std::vector<ThreadInfo> threads { { .Index = 0, .Id = 3 } };

        MemoryCaptureSink sink;
        sink.Begin(session);
        sink.Write(0, std::span(&record, 1));
        sink.End(Time::ClockSample::Take(), threads);

        const auto& capture = sink.GetCapture();
        EXPECT_TRUE(capture.Complete);
        ASSERT_EQ(capture.Threads.size(), 1U);
        EXPECT_EQ(capture.Threads[0].Info.Id, 3U);
        EXPECT_EQ(capture.Threads[0].Records.size(), 1U);
        EXPECT_EQ(capture.Modules.at(0).Name, "Scope");
    }

    TEST(CaptureTest, GetThreadAddsTheMissingThreads)
    {
        Capture capture;
        capture.GetThread(2);

        ASSERT_EQ(capture.Threads.size(), 3U);
        for (uint32_t i = 0; i < 3; ++i)
            EXPECT_EQ(capture.Threads[i].Info.Index, i);
    }

    TEST(FormatDurationTest, PicksAReadableUnit)
    {
        EXPECT_EQ(FormatDuration(850), "850 ns");
        EXPECT_EQ(FormatDuration(12'500), "12.50 µs");
        EXPECT_EQ(FormatDuration(3'200'000), "3.20 ms");
        EXPECT_EQ(FormatDuration(1'250'000'000), "1.250 s");
    }

    TEST(FormatDurationTest, NeverRoundsUpToTheNextUnit)
    {
        EXPECT_EQ(FormatDuration(999.4), "999 ns");
        EXPECT_EQ(FormatDuration(999.7), "1.00 µs");
        EXPECT_EQ(FormatDuration(999'996), "1.00 ms");
        EXPECT_EQ(FormatDuration(999'996'000), "1.000 s");
    }

    TEST(TraceTest, StaysValidWithBadNamesAndValues)
    {
        auto capture = MakeCapture(1000);
        const auto scope = AddModule(capture, "Bad\xff name \xe2\x82 and €");
        const auto counter = AddModule(capture, "Ratio", EModuleKind::Counter);
        const auto value = [&](uint64_t time, double number) {
            return TestRecord { .Kind = ERecordKind::Counter,
                                .Module = counter,
                                .Start = time,
                                .End = std::bit_cast<uint64_t>(number) };
        };
        AddThread(capture, 1, "Main",
                  { { .Module = scope, .Start = 0, .End = 10 },
                    value(20, std::numeric_limits<double>::quiet_NaN()),
                    value(30, std::numeric_limits<double>::infinity()),
                    value(40, 2.0) });

        std::ostringstream out;
        WriteTrace(out, capture);
        const auto text = out.str();

        EXPECT_EQ(text.find("nan"), std::string::npos);
        EXPECT_EQ(text.find("inf"), std::string::npos);
        EXPECT_EQ(text.find('\xff'), std::string::npos);
        // Each invalid byte is replaced, and the valid "€" is kept.
        EXPECT_NE(text.find(R"("Bad\ufffd name \ufffd\ufffd and €")"),
                  std::string::npos)
            << text;
        EXPECT_NE(text.find(R"("value":2)"), std::string::npos);

        // Not finite: left out of the statistics too.
        const auto analysis = Analyze(capture);
        ASSERT_EQ(analysis.Counters.size(), 1U);
        EXPECT_EQ(analysis.Counters[0].Count, 1U);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Min, 2.0);
        EXPECT_DOUBLE_EQ(analysis.Counters[0].Mean, 2.0);
    }

    class ReportsTest : public testing::Test
    {
    protected:
        ReportsTest() : m_capture { MakeCapture(1'000'000) }
        {
            m_capture.Session.HypervisorPresent = true;
            m_capture.Session.OptimizedLibrary = false;
            m_capture.Session.MeasurementCostNs = 20.0;

            const auto update = AddModule(m_capture, "Update, \"main\"");
            const auto mutex =
                AddModule(m_capture, "Queue", EModuleKind::Mutex);
            const auto flow = AddModule(m_capture, "Task", EModuleKind::Flow);
            const auto counter =
                AddModule(m_capture, "Items", EModuleKind::Counter);
            const auto frame =
                AddModule(m_capture, "Frame", EModuleKind::Frame);

            AddThread(m_capture, 10, "Main",
                      { { .Kind = ERecordKind::Frame,
                          .Module = frame,
                          .Start = 0,
                          .End = 0 },
                        { .Kind = ERecordKind::LockHold,
                          .Module = mutex,
                          .Start = 100,
                          .End = 5000 },
                        { .Kind = ERecordKind::FlowSend,
                          .Module = flow,
                          .Start = 5100,
                          .End = 5100,
                          .Id = 1 },
                        { .Kind = ERecordKind::CpuTime,
                          .Module = update,
                          .Start = 1000,
                          .End = 2000 },
                        { .Module = update, .Start = 50, .End = 6000 },
                        { .Kind = ERecordKind::Frame,
                          .Module = frame,
                          .Start = 16'000,
                          .End = 16'000 } });
            AddThread(m_capture, 20, "Worker\tA",
                      { { .Kind = ERecordKind::LockWait,
                          .Module = mutex,
                          .Start = 200,
                          .End = 5010 },
                        { .Kind = ERecordKind::FlowReceive,
                          .Module = flow,
                          .Start = 7000,
                          .End = 7000,
                          .Id = 1 },
                        { .Kind = ERecordKind::Counter,
                          .Module = counter,
                          .Start = 7100,
                          .End = std::bit_cast<uint64_t>(42.0) } });
            m_capture.Threads[1].Info.DroppedRecords = 3;
            m_analysis = Analyze(m_capture);
        }

        Capture m_capture;
        Analysis m_analysis;
    };

    TEST_F(ReportsTest, SummaryExplainsTheSession)
    {
        // The line about the wait for the mutex.
        constexpr const char* Blocker =
            "Worker\tA (20) waited 4.81 µs in 1 waits for Queue, held by Main "
            "(10) in Update, \"main\"";

        std::ostringstream out;
        WriteSummary(out, m_capture, m_analysis);
        const auto text = out.str();

        for (const auto* expected :
             { "dropped because a buffer was full", "virtual machine",
               "without optimizations", "Update, \"main\"", Blocker,
               "Call tree", "CPU time", "Off CPU", "Flows", "Counters",
               "Slowest frames of Main" })
            EXPECT_NE(text.find(expected), std::string::npos) << expected;
    }

    TEST_F(ReportsTest, CsvHasAQuotedRowForEachScope)
    {
        std::ostringstream out;
        WriteCsv(out, m_capture, m_analysis);
        const auto text = out.str();

        EXPECT_TRUE(text.starts_with("module,thread,thread_id,"));
        EXPECT_NE(text.find("\"Update, \"\"main\"\"\",all,0,,1,5950,"),
                  std::string::npos)
            << text;
        EXPECT_NE(text.find("\"Update, \"\"main\"\"\",0,10,Main,1,5950,"),
                  std::string::npos)
            << text;
    }

    TEST_F(ReportsTest, TraceHasEveryKindOfEvent)
    {
        std::ostringstream out;
        WriteTrace(out, m_capture);
        const auto text = out.str();

        for (const auto* expected :
             { R"json("ph":"X","name":"Update, \"main\"")json",
               R"json("name":"Worker\tA (20)")json",
               R"json("ph":"C","name":"Items")json", R"json("value":42)json",
               R"json({"ph":"s","name":"Task")json",
               R"json({"ph":"f","bp":"e","name":"Task")json",
               R"json("name":"Hold: Queue")json",
               R"json("name":"Frame","cat":"frame")json" })
            EXPECT_NE(text.find(expected), std::string::npos) << expected;
    }
} // namespace Utils::Benchmark
