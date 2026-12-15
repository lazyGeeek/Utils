#include "utils/benchmark/reports.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace Utils::Benchmark
{
    std::string FormatDuration(double nanoseconds)
    {
        const double value = std::abs(nanoseconds);

        if (value < 999.5)
            return std::format("{:.0f} ns", nanoseconds);

        if (value < 999'995.0)
            return std::format("{:.2f} µs", nanoseconds / 1e3);

        if (value < 999'995'000.0)
            return std::format("{:.2f} ms", nanoseconds / 1e6);

        return std::format("{:.3f} s", nanoseconds / 1e9);
    }

    namespace
    {
        constexpr std::size_t MaxRows = 30;
        constexpr std::size_t MaxCallTreeLines = 200;
        constexpr std::size_t MaxCallTreeDepth = 16;
        constexpr double HighOverhead = 0.05;

        class Table
        {
        public:
            explicit Table(std::vector<std::string> header)
            {
                m_rows.push_back(std::move(header));
            }

            void Add(std::vector<std::string> row)
            {
                m_rows.push_back(std::move(row));
            }

            void Write(std::ostream& out, std::size_t leftColumns = 1) const
            {
                std::vector<std::size_t> widths;
                for (const auto& row : m_rows) {
                    widths.resize(std::max(widths.size(), row.size()));
                    for (std::size_t i = 0; i < row.size(); ++i)
                        widths[i] = std::max(widths[i], displayWidth(row[i]));
                }

                for (const auto& row : m_rows) {
                    std::string line = "  ";
                    for (std::size_t i = 0; i < row.size(); ++i) {
                        const std::string padding(
                            widths[i] - displayWidth(row[i]), ' ');
                        line += i < leftColumns ? row[i] + padding
                                                : padding + row[i];
                        line += "  ";
                    }
                    while (line.ends_with(' '))
                        line.pop_back();
                    out << line << '\n';
                }
            }

        private:
            static std::size_t displayWidth(std::string_view text)
            {
                return static_cast<std::size_t>(
                    std::ranges::count_if(text, [](char c) {
                        return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U;
                    }));
            }

            std::vector<std::vector<std::string>> m_rows;
        };

        std::string ThreadName(const Capture& capture, uint32_t index)
        {
            if (index == AllThreads)
                return "all";
            if (index >= capture.Threads.size())
                return std::format("Thread {}", index);

            const auto& info = capture.Threads[index].Info;
            if (info.Name.empty())
                return info.Id != 0 ? std::format("Thread {}", info.Id)
                                    : std::format("Thread #{}", index);
            return std::format("{} ({})", info.Name, info.Id);
        }

        std::string ModuleName(const Capture& capture, uint32_t module)
        {
            return module < capture.Modules.size()
                       ? capture.Modules[module].Name
                       : std::string("?");
        }

        std::string Percent(double part, double whole)
        {
            return whole > 0.0 ? std::format("{:.1f}%", 100.0 * part / whole)
                               : std::string("-");
        }

        void WriteHeading(std::ostream& out, std::string_view title)
        {
            out << '\n' << title << '\n';
        }

        std::vector<std::string> Warnings(const Capture& capture,
                                          const Analysis& analysis)
        {
            std::vector<std::string> warnings;
            const auto& session = capture.Session;

            if (!capture.Complete)
                warnings.emplace_back(
                    "The session didn't end with Stop. The results end at the "
                    "last data that was written.");
            if (analysis.DroppedRecords != 0)
                warnings.push_back(std::format(
                    "{} records were dropped because a buffer was full, so "
                    "results are incomplete. Increase RecordsPerThread.",
                    analysis.DroppedRecords));
            if (!session.InvariantClock)
                warnings.emplace_back(
                    "The CPU doesn't report a counter with a constant rate. "
                    "Durations may be wrong if its speed changed.");
            if (session.HypervisorPresent)
                warnings.emplace_back(
                    "This ran in a virtual machine. The host can pause it, "
                    "which makes some measurements longer.");
            if (!session.OptimizedLibrary)
                warnings.emplace_back(
                    "Utils was built without optimizations, so measuring cost "
                    "more than in a release build.");
            if (analysis.TopLevelNs > 0.0 &&
                analysis.OverheadNs > HighOverhead * analysis.TopLevelNs)
                warnings.push_back(std::format(
                    "Measuring cost about {} of the measured time. Remove "
                    "scopes from code that runs very often.",
                    Percent(analysis.OverheadNs, analysis.TopLevelNs)));

            return warnings;
        }

        void WriteSession(std::ostream& out, const Capture& capture,
                          const Analysis& analysis)
        {
            WriteHeading(out, "Session");
            Table table({ "", "" });
            table.Add({ "Duration", FormatDuration(analysis.DurationNs) });
            table.Add({ "Threads", std::to_string(capture.Threads.size()) });
            table.Add({ "Records", std::to_string(analysis.Records) });
            table.Add({ "Dropped", std::to_string(analysis.DroppedRecords) });
            if (analysis.NanosecondsPerTick > 0.0)
                table.Add({ "Clock",
                            std::format("{:.3f} GHz",
                                        1.0 / analysis.NanosecondsPerTick) });
            table.Add(
                { "Measurement cost",
                  std::format(
                      "{} each ({} with CPU time), about {} in total, {} of "
                      "measured time",
                      FormatDuration(capture.Session.MeasurementCostNs),
                      FormatDuration(capture.Session.MeasurementCostNs +
                                     capture.Session.CpuMeasurementCostNs),
                      FormatDuration(analysis.OverheadNs),
                      Percent(analysis.OverheadNs, analysis.TopLevelNs)) });
            table.Write(out, 2);
        }

        void WriteThreads(std::ostream& out, const Capture& capture)
        {
            WriteHeading(out, "Threads");
            Table table({ "Thread", "Records", "Dropped" });
            for (const auto& thread : capture.Threads)
                table.Add({ ThreadName(capture, thread.Info.Index),
                            std::to_string(thread.Records.size()),
                            std::to_string(thread.Info.DroppedRecords) });
            table.Write(out);
        }

        void WriteScopes(std::ostream& out, const Capture& capture,
                         const Analysis& analysis, bool allThreads)
        {
            WriteHeading(out, allThreads ? "Scopes of all threads, by self time"
                                         : "Scopes by thread, by self time");
            Table table({ "Module", "Thread", "Calls", "Total", "Self",
                          "Blocked", "Waiting", "Mean", "p50", "p95", "p99",
                          "Max" });

            std::size_t rows = 0;
            for (const auto& scope : analysis.Scopes) {
                if ((scope.Thread == AllThreads) != allThreads)
                    continue;
                if (++rows > MaxRows)
                    break;

                const auto& inclusive = scope.Inclusive;
                table.Add({ ModuleName(capture, scope.Module),
                            ThreadName(capture, scope.Thread),
                            std::to_string(inclusive.Count),
                            FormatDuration(inclusive.TotalNs),
                            FormatDuration(scope.SelfNs),
                            FormatDuration(scope.BlockedNs),
                            FormatDuration(scope.WaitingNs),
                            FormatDuration(inclusive.GetMeanNs()),
                            FormatDuration(inclusive.P50Ns),
                            FormatDuration(inclusive.P95Ns),
                            FormatDuration(inclusive.P99Ns),
                            FormatDuration(inclusive.MaxNs) });
            }
            table.Write(out, 2);
        }

        void WriteCpu(std::ostream& out, const Capture& capture,
                      const Analysis& analysis)
        {
            Table table({ "Module", "Thread", "Calls", "Wall", "CPU", "Off CPU",
                          "Voluntary switches", "Involuntary switches" });
            bool any = false;

            for (const auto& scope : analysis.Scopes) {
                if (scope.CpuMeasured == 0)
                    continue;
                any = true;

                const bool hasSwitches = scope.VoluntarySwitches != 0 ||
                                         scope.InvoluntarySwitches != 0;
                table.Add(
                    { ModuleName(capture, scope.Module),
                      ThreadName(capture, scope.Thread),
                      std::to_string(scope.CpuMeasured),
                      FormatDuration(scope.Inclusive.TotalNs),
                      FormatDuration(scope.CpuNs),
                      FormatDuration(scope.OffCpuNs),
                      hasSwitches ? std::to_string(scope.VoluntarySwitches)
                                  : "-",
                      hasSwitches ? std::to_string(scope.InvoluntarySwitches)
                                  : "-" });
            }

            if (!any)
                return;
            WriteHeading(out, "CPU time");
            table.Write(out, 2);
        }

        void WriteCallTree(std::ostream& out, const Capture& capture,
                           const Analysis& analysis)
        {
            const auto& tree = analysis.CallTree;
            if (tree.size() <= 1)
                return;

            WriteHeading(out, "Call tree");
            Table table({ "Module", "Calls", "Total", "Self" });
            std::size_t lines = 0;

            const std::function<void(uint32_t, std::size_t)> add =
                [&](uint32_t node, std::size_t depth) {
                    auto children = tree[node].Children;
                    std::ranges::sort(children, [&](uint32_t a, uint32_t b) {
                        return tree[a].TotalNs > tree[b].TotalNs;
                    });

                    for (const uint32_t child : children) {
                        if (++lines > MaxCallTreeLines)
                            return;

                        const auto& entry = tree[child];
                        table.Add({ std::string(2 * depth, ' ') +
                                        ModuleName(capture, entry.Module),
                                    std::to_string(entry.Count),
                                    FormatDuration(entry.TotalNs),
                                    FormatDuration(entry.SelfNs) });
                        if (depth + 1 < MaxCallTreeDepth)
                            add(child, depth + 1);
                    }
                };
            add(0, 0);
            table.Write(out);
        }

        void WriteLocks(std::ostream& out, const Capture& capture,
                        const Analysis& analysis)
        {
            if (analysis.Locks.empty())
                return;

            WriteHeading(out, "Mutexes, by wait time");
            Table table({ "Mutex", "Holds", "Hold total", "Hold max",
                          "Shared holds", "Contended", "Wait total", "Wait max",
                          "Wait p99", "Condition waits", "Condition total" });
            for (const auto& lock : analysis.Locks) {
                table.Add({ ModuleName(capture, lock.Module),
                            std::to_string(lock.Hold.Count),
                            FormatDuration(lock.Hold.TotalNs),
                            FormatDuration(lock.Hold.MaxNs),
                            std::to_string(lock.SharedHold.Count),
                            std::to_string(lock.Wait.Count),
                            FormatDuration(lock.Wait.TotalNs),
                            FormatDuration(lock.Wait.MaxNs),
                            FormatDuration(lock.Wait.P99Ns),
                            std::to_string(lock.ConditionWait.Count),
                            FormatDuration(lock.ConditionWait.TotalNs) });
            }
            table.Write(out);

            bool heading = false;
            for (const auto& lock : analysis.Locks) {
                for (const auto& blocker : lock.Blockers) {
                    if (!heading) {
                        WriteHeading(out, "Who blocked whom");
                        heading = true;
                    }

                    out << std::format(
                        "  {} waited {} in {} waits for {}, held by {}",
                        ThreadName(capture, blocker.WaitingThread),
                        FormatDuration(blocker.WaitNs), blocker.Count,
                        ModuleName(capture, lock.Module),
                        ThreadName(capture, blocker.HoldingThread));
                    if (blocker.HoldingScope != NoModule)
                        out << " in "
                            << ModuleName(capture, blocker.HoldingScope);
                    out << '\n';
                }
            }
        }

        void WriteFlows(std::ostream& out, const Capture& capture,
                        const Analysis& analysis)
        {
            if (analysis.Flows.empty())
                return;

            WriteHeading(out, "Flows, from Send to Receive");
            Table table({ "Flow", "Sent", "Received", "On another thread",
                          "Mean", "p50", "p99", "Max" });
            for (const auto& flow : analysis.Flows) {
                table.Add({ ModuleName(capture, flow.Module),
                            std::to_string(flow.Sent),
                            std::to_string(flow.Latency.Count),
                            std::to_string(flow.OtherThread),
                            FormatDuration(flow.Latency.GetMeanNs()),
                            FormatDuration(flow.Latency.P50Ns),
                            FormatDuration(flow.Latency.P99Ns),
                            FormatDuration(flow.Latency.MaxNs) });
            }
            table.Write(out);
        }

        void WriteCounters(std::ostream& out, const Capture& capture,
                           const Analysis& analysis)
        {
            if (analysis.Counters.empty())
                return;

            WriteHeading(out, "Counters");
            Table table({ "Counter", "Values", "Min", "Max", "Mean", "Last" });
            for (const auto& counter : analysis.Counters) {
                table.Add({ ModuleName(capture, counter.Module),
                            std::to_string(counter.Count),
                            std::format("{:g}", counter.Min),
                            std::format("{:g}", counter.Max),
                            std::format("{:g}", counter.Mean),
                            std::format("{:g}", counter.Last) });
            }
            table.Write(out);
        }

        void WriteFrames(std::ostream& out, const Capture& capture,
                         const Analysis& analysis)
        {
            if (analysis.Frames.empty())
                return;

            WriteHeading(out, "Frames");
            Table table(
                { "Thread", "Frames", "Mean", "p50", "p95", "p99", "Max" });
            for (const auto& frames : analysis.Frames) {
                const auto& stats = frames.Frames;
                table.Add({ ThreadName(capture, frames.Thread),
                            std::to_string(stats.Count),
                            FormatDuration(stats.GetMeanNs()),
                            FormatDuration(stats.P50Ns),
                            FormatDuration(stats.P95Ns),
                            FormatDuration(stats.P99Ns),
                            FormatDuration(stats.MaxNs) });
            }
            table.Write(out);

            for (const auto& frames : analysis.Frames) {
                WriteHeading(out,
                             std::format("Slowest frames of {}",
                                         ThreadName(capture, frames.Thread)));
                Table slowest({ "Start", "Duration" });
                for (const auto& frame : frames.Slowest)
                    slowest.Add({ FormatDuration(frame.StartNs),
                                  FormatDuration(frame.DurationNs) });
                slowest.Write(out, 0);
            }
        }

        std::string CsvField(std::string_view text)
        {
            if (text.find_first_of(",\"\n\r") == std::string_view::npos)
                return std::string(text);

            std::string field(1, '"');
            for (const char c : text) {
                if (c == '"')
                    field += '"';
                field += c;
            }
            return field + '"';
        }

        std::size_t GetUtf8Length(std::string_view text)
        {
            const auto byte = [&](std::size_t i) {
                return static_cast<unsigned char>(text[i]);
            };

            std::size_t length = 0;
            uint32_t codePoint = 0;
            uint32_t minimum = 0;

            if (byte(0) < 0x80U)
                return 1;

            if ((byte(0) & 0xE0U) == 0xC0U) {
                length = 2;
                codePoint = byte(0) & 0x1FU;
                minimum = 0x80;
            } else if ((byte(0) & 0xF0U) == 0xE0U) {
                length = 3;
                codePoint = byte(0) & 0x0FU;
                minimum = 0x800;
            } else if ((byte(0) & 0xF8U) == 0xF0U) {
                length = 4;
                codePoint = byte(0) & 0x07U;
                minimum = 0x10000;
            } else {
                return 0;
            }

            if (text.size() < length)
                return 0;

            for (std::size_t i = 1; i < length; ++i) {
                if ((byte(i) & 0xC0U) != 0x80U)
                    return 0;
                codePoint = (codePoint << 6U) | (byte(i) & 0x3FU);
            }

            const bool surrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;

            if (codePoint < minimum || codePoint > 0x10FFFF || surrogate)
                return 0;

            return length;
        }

        void JsonString(std::string& out, std::string_view text)
        {
            out += '"';

            while (!text.empty()) {
                const char c = text.front();
                const std::size_t length = GetUtf8Length(text);

                if (length == 0) {
                    out += "\\ufffd";
                    text.remove_prefix(1);
                    continue;
                }

                switch (c) {
                case '"':
                    out += R"(\")";
                    break;
                case '\\':
                    out += R"(\\)";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20)
                        out +=
                            std::format("\\u{:04x}", static_cast<unsigned>(c));
                    else
                        out += text.substr(0, length);
                }
                text.remove_prefix(length);
            }
            out += '"';
        }
    } // namespace

    void WriteSummary(std::ostream& out, const Capture& capture,
                      const Analysis& analysis)
    {
        out << "Benchmark summary\n=================\n";

        const auto warnings = Warnings(capture, analysis);

        if (!warnings.empty()) {
            WriteHeading(out, "Warnings");

            for (const auto& warning : warnings)
                out << "  - " << warning << '\n';
        }

        WriteSession(out, capture, analysis);
        WriteThreads(out, capture);
        WriteScopes(out, capture, analysis, true);
        WriteScopes(out, capture, analysis, false);
        WriteCpu(out, capture, analysis);
        WriteCallTree(out, capture, analysis);
        WriteLocks(out, capture, analysis);
        WriteFlows(out, capture, analysis);
        WriteCounters(out, capture, analysis);
        WriteFrames(out, capture, analysis);
    }

    void WriteCsv(std::ostream& out, const Capture& capture,
                  const Analysis& analysis)
    {
        out << "module,thread,thread_id,thread_name,calls,total_ns,self_ns,"
               "blocked_ns,waiting_ns,mean_ns,min_ns,p50_ns,p95_ns,p99_ns,"
               "max_ns,cpu_ns,off_cpu_ns\n";

        for (const auto& scope : analysis.Scopes) {
            std::string thread = "all";
            uint64_t threadId = 0;
            std::string threadName;

            if (scope.Thread != AllThreads &&
                scope.Thread < capture.Threads.size()) {
                const auto& info = capture.Threads[scope.Thread].Info;
                thread = std::to_string(scope.Thread);
                threadId = info.Id;
                threadName = info.Name;
            }

            const auto& inclusive = scope.Inclusive;
            out << std::format(
                "{},{},{},{},{},{:.0f},{:.0f},{:.0f},{:.0f},{:.0f},{:.0f},"
                "{:.0f},{:.0f},{:.0f},{:.0f},{:.0f},{:.0f}\n",
                CsvField(ModuleName(capture, scope.Module)), thread, threadId,
                CsvField(threadName), inclusive.Count, inclusive.TotalNs,
                scope.SelfNs, scope.BlockedNs, scope.WaitingNs,
                inclusive.GetMeanNs(), inclusive.MinNs, inclusive.P50Ns,
                inclusive.P95Ns, inclusive.P99Ns, inclusive.MaxNs, scope.CpuNs,
                scope.OffCpuNs);
        }
    }

    void WriteTrace(std::ostream& out, const Capture& capture)
    {
        constexpr uint32_t HoldTrack = 100'000;
        constexpr uint32_t FrameTrack = 200'000;

        const Time::TickConverter converter(capture.Session.Start, capture.End);
        const auto start = capture.Session.Start.Ticks;
        const auto toMicroseconds = [&](uint64_t ticks) {
            return ticks >= start
                       ? converter.ToNanoseconds(ticks - start) / 1e3
                       : -converter.ToNanoseconds(start - ticks) / 1e3;
        };

        std::string json = R"({"displayTimeUnit":"ns","traceEvents":[)";
        json += '\n';
        bool first = true;

        const auto begin = [&] {
            if (!first)
                json += ",\n";
            first = false;
        };

        const auto name = [&](uint32_t module) {
            JsonString(json, ModuleName(capture, module));
        };

        const auto trackName = [&](uint32_t track, std::string_view text) {
            begin();
            json += std::format(
                R"({{"ph":"M","pid":1,"tid":{},"name":"thread_name","args":{{"name":)",
                track);
            JsonString(json, text);
            json += "}}";
        };

        for (const auto& thread : capture.Threads) {
            const auto index = thread.Info.Index;
            const auto threadName = ThreadName(capture, index);

            trackName(index, threadName);
            trackName(HoldTrack + index, threadName + ": mutexes");

            std::optional<uint64_t> lastFrame;
            bool frames = false;

            for (const auto& record : thread.Records) {
                const double time = toMicroseconds(record.Start);
                const double duration = record.End >= record.Start
                                            ? toMicroseconds(record.End) - time
                                            : 0.0;

                switch (record.Kind) {
                case ERecordKind::Scope:
                case ERecordKind::LockWait:
                case ERecordKind::SharedLockWait:
                case ERecordKind::ConditionWait:
                case ERecordKind::LockHold:
                case ERecordKind::SharedLockHold: {
                    const bool hold =
                        record.Kind == ERecordKind::LockHold ||
                        record.Kind == ERecordKind::SharedLockHold;
                    const char* category =
                        record.Kind == ERecordKind::Scope ? "scope"
                        : hold                            ? "hold"
                        : record.Kind == ERecordKind::ConditionWait
                            ? "condition"
                            : "wait";

                    begin();
                    json += R"({"ph":"X","name":)";
                    if (record.Kind == ERecordKind::Scope) {
                        name(record.Module);
                    } else {
                        JsonString(
                            json,
                            std::format("{}: {}", hold ? "Hold" : "Wait",
                                        ModuleName(capture, record.Module)));
                    }
                    json += std::format(
                        R"(,"cat":"{}","pid":1,"tid":{},"ts":{:.3f},"dur":{:.3f}}})",
                        category, hold ? HoldTrack + index : index, time,
                        duration);
                    break;
                }
                case ERecordKind::Counter:
                    if (!std::isfinite(std::bit_cast<double>(record.End)))
                        break;
                    begin();
                    json += R"({"ph":"C","name":)";
                    name(record.Module);
                    json += std::format(
                        R"(,"pid":1,"ts":{:.3f},"args":{{"value":{}}}}})", time,
                        std::bit_cast<double>(record.End));
                    break;
                case ERecordKind::Frame:
                    if (lastFrame) {
                        const double frameStart = toMicroseconds(*lastFrame);
                        begin();
                        json += std::format(
                            R"({{"ph":"X","name":"Frame","cat":"frame","pid":1,"tid":{},"ts":{:.3f},"dur":{:.3f}}})",
                            FrameTrack + index, frameStart, time - frameStart);
                        frames = true;
                    }
                    lastFrame = record.Start;
                    break;
                case ERecordKind::FlowSend:
                case ERecordKind::FlowReceive: {
                    const bool send = record.Kind == ERecordKind::FlowSend;
                    begin();
                    json += send ? R"({"ph":"s","name":)"
                                 : R"({"ph":"f","bp":"e","name":)";
                    name(record.Module);
                    json += std::format(
                        R"(,"cat":"flow","id":{},"pid":1,"tid":{},"ts":{:.3f}}})",
                        (static_cast<uint64_t>(record.Module) << 32U) |
                            record.Id,
                        index, time);
                    break;
                }
                case ERecordKind::CpuTime:
                case ERecordKind::ContextSwitches:
                    break;
                }
            }

            if (frames)
                trackName(FrameTrack + index, threadName + ": frames");
        }

        json += "\n]}\n";
        out << json;
    }
} // namespace Utils::Benchmark
