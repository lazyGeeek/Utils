#include "utils/benchmark/analysis.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <ranges>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace Utils::Benchmark
{
    std::size_t Histogram::getBucket(uint64_t value) noexcept
    {
        if (value < SubBuckets)
            return static_cast<std::size_t>(value);

        const auto shift =
            static_cast<unsigned>(std::bit_width(value)) - 1 - SubBucketBits;

        const uint64_t subBucket = (value >> shift) - SubBuckets;

        return static_cast<std::size_t>(SubBuckets * (shift + 1) + subBucket);
    }

    double Histogram::getBucketValue(std::size_t bucket) noexcept
    {
        if (bucket < SubBuckets)
            return static_cast<double>(bucket);

        const auto shift = (bucket / SubBuckets) - 1;
        const auto subBucket = bucket % SubBuckets;
        const double lower =
            std::ldexp(static_cast<double>(SubBuckets + subBucket),
                       static_cast<int>(shift));
        const double width = std::ldexp(1.0, static_cast<int>(shift));

        return lower + ((width - 1.0) / 2.0);
    }

    void Histogram::Add(double nanoseconds)
    {
        const double value = std::max(nanoseconds, 0.0);
        const auto bucket =
            getBucket(static_cast<uint64_t>(std::llround(value)));

        if (m_buckets.size() <= bucket)
            m_buckets.resize(bucket + 1);

        ++m_buckets[bucket];
        ++m_count;

        m_total += value;
        m_min = std::min(m_min, value);
        m_max = std::max(m_max, value);
    }

    void Histogram::Merge(const Histogram& other)
    {
        if (m_buckets.size() < other.m_buckets.size())
            m_buckets.resize(other.m_buckets.size());

        for (std::size_t i = 0; i < other.m_buckets.size(); ++i)
            m_buckets[i] += other.m_buckets[i];

        m_count += other.m_count;
        m_total += other.m_total;

        m_min = std::min(m_min, other.m_min);
        m_max = std::max(m_max, other.m_max);
    }

    double Histogram::GetPercentile(double percentile) const
    {
        if (m_count == 0)
            return 0.0;

        const auto rank = std::clamp<uint64_t>(
            static_cast<uint64_t>(
                std::ceil(percentile * static_cast<double>(m_count))),
            1, m_count);

        if (rank == m_count)
            return m_max;

        uint64_t seen = 0;

        for (std::size_t bucket = 0; bucket < m_buckets.size(); ++bucket) {
            seen += m_buckets[bucket];

            if (seen >= rank)
                return std::clamp(getBucketValue(bucket), m_min, m_max);
        }

        return m_max;
    }

    DurationStats DurationStats::From(const Histogram& histogram)
    {
        return { .Count = histogram.GetCount(),
                 .TotalNs = histogram.GetTotal(),
                 .MinNs = histogram.GetMin(),
                 .MaxNs = histogram.GetMax(),
                 .P50Ns = histogram.GetPercentile(0.50),
                 .P95Ns = histogram.GetPercentile(0.95),
                 .P99Ns = histogram.GetPercentile(0.99) };
    }

    namespace
    {
        constexpr std::size_t SlowestFrames = 10;
        constexpr std::size_t MaxBlockers = 5;
        constexpr int MaxHolderSearch = 64;

        struct ScopeAccumulator
        {
            Histogram Inclusive;
            ScopeStats Stats;
        };

        struct HoldInterval
        {
            uint32_t Thread = 0;
            double Start = 0.0;
            double End = 0.0;
            uint32_t Scope = NoModule;
        };

        struct WaitInterval
        {
            uint32_t Thread = 0;
            double Start = 0.0;
            double End = 0.0;
        };

        struct LockAccumulator
        {
            Histogram Hold;
            Histogram SharedHold;
            Histogram Wait;
            Histogram ConditionWait;
            std::vector<HoldInterval> Holds;
            std::vector<WaitInterval> Waits;
        };

        struct ScopeTimes
        {
            double Duration = 0.0;
            double Self = 0.0;
            double Blocked = 0.0;
            double Waiting = 0.0;
        };

        struct Usage
        {
            double CpuNs = 0.0;
            std::optional<std::pair<uint64_t, uint64_t>> Switches;
        };

        class Analyzer
        {
        public:
            explicit Analyzer(const Capture& capture)
                : m_capture { capture },
                  m_converter { capture.Session.Start, capture.End }
            {
                m_result.NanosecondsPerTick =
                    m_converter.GetNanosecondsPerTick();
                m_result.DurationNs = m_converter.ToNanoseconds(
                    capture.End.Ticks - capture.Session.Start.Ticks);
                m_result.CallTree.emplace_back();
            }

            Analysis Run()
            {
                for (const auto& thread : m_capture.Threads) {
                    m_result.Records += thread.Records.size();
                    m_result.DroppedRecords += thread.Info.DroppedRecords;
                    analyzeThread(thread);
                }

                finishScopes();
                finishLocks();
                finishFlows();
                finishCounters();

                m_result.OverheadNs =
                    (static_cast<double>(m_result.Measurements) *
                     m_capture.Session.MeasurementCostNs) +
                    (static_cast<double>(m_result.CpuMeasurements) *
                     m_capture.Session.CpuMeasurementCostNs);
                return std::move(m_result);
            }

        private:
            [[nodiscard]] double toTime(uint64_t ticks) const
            {
                const auto start = m_capture.Session.Start.Ticks;
                return ticks >= start
                           ? m_converter.ToNanoseconds(ticks - start)
                           : -m_converter.ToNanoseconds(start - ticks);
            }

            [[nodiscard]] double toDuration(const CapturedRecord& record) const
            {
                return record.End >= record.Start
                           ? m_converter.ToNanoseconds(record.End -
                                                       record.Start)
                           : 0.0;
            }

            uint32_t getChild(uint32_t parent, uint32_t module)
            {
                const auto key =
                    (static_cast<uint64_t>(parent) << 32U) | module;

                const auto [it, added] = m_nodes.try_emplace(
                    key, static_cast<uint32_t>(m_result.CallTree.size()));

                if (added) {
                    m_result.CallTree.push_back(
                        { .Module = module, .Parent = parent });
                    m_result.CallTree[parent].Children.push_back(it->second);
                }

                return it->second;
            }

            void analyzeThread(const CapturedThread& thread)
            {
                const auto& records = thread.Records;
                const auto threadIndex = thread.Info.Index;

                std::vector<double> self(records.size(), 0.0);
                std::vector<double> blocked(records.size(), 0.0);
                std::vector<double> waiting(records.size(), 0.0);
                std::vector<uint32_t> nodes(records.size(), 0);

                struct Open
                {
                    uint64_t Start;
                    uint16_t Depth;
                    std::size_t Index;
                };

                std::vector<Open> open;

                for (std::size_t i = records.size(); i-- > 0;) {
                    const auto& record = records[i];

                    if (!IsNested(record.Kind))
                        continue;

                    while (!open.empty() && (open.back().Start > record.Start ||
                                             open.back().Depth >= record.Depth))
                        open.pop_back();

                    const std::optional<std::size_t> parent =
                        open.empty() ? std::nullopt
                                     : std::optional(open.back().Index);

                    const double duration = toDuration(record);

                    if (parent)
                        self[*parent] -= duration;

                    if (record.Kind == ERecordKind::Scope) {
                        self[i] += duration;
                        nodes[i] = getChild(parent ? nodes[*parent] : 0,
                                            record.Module);
                        open.push_back({ .Start = record.Start,
                                         .Depth = record.Depth,
                                         .Index = i });
                        if (!parent)
                            m_result.TopLevelNs += duration;
                    } else if (parent &&
                               record.Kind == ERecordKind::ConditionWait) {
                        waiting[*parent] += duration;
                    } else if (parent) {
                        blocked[*parent] += duration;
                    }
                }

                std::map<uint32_t, Histogram> frames;
                std::optional<double> lastFrame;
                std::vector<Frame> frameList;

                for (std::size_t i = 0; i < records.size(); ++i) {
                    const auto& record = records[i];

                    switch (record.Kind) {
                    case ERecordKind::Scope:
                        ++m_result.Measurements;
                        addScope(threadIndex, records, i,
                                 { .Duration = toDuration(record),
                                   .Self = self[i],
                                   .Blocked = blocked[i],
                                   .Waiting = waiting[i] });
                        addNode(nodes[i], { .Duration = toDuration(record),
                                            .Self = self[i] });
                        break;
                    case ERecordKind::LockWait:
                    case ERecordKind::SharedLockWait:
                        m_locks[record.Module].Wait.Add(toDuration(record));
                        m_locks[record.Module].Waits.push_back(
                            { .Thread = threadIndex,
                              .Start = toTime(record.Start),
                              .End = toTime(record.End) });
                        break;
                    case ERecordKind::LockHold:
                    case ERecordKind::SharedLockHold: {
                        ++m_result.Measurements;
                        auto& lock = m_locks[record.Module];
                        (record.Kind == ERecordKind::LockHold ? lock.Hold
                                                              : lock.SharedHold)
                            .Add(toDuration(record));
                        lock.Holds.push_back({ .Thread = threadIndex,
                                               .Start = toTime(record.Start),
                                               .End = toTime(record.End) });
                        break;
                    }
                    case ERecordKind::ConditionWait:
                        m_locks[record.Module].ConditionWait.Add(
                            toDuration(record));
                        break;
                    case ERecordKind::Counter: {
                        const auto value = std::bit_cast<double>(record.End);
                        if (std::isfinite(value))
                            m_counters[record.Module].emplace_back(record.Start,
                                                                   value);
                        break;
                    }
                    case ERecordKind::Frame: {
                        const double time = toTime(record.Start);
                        if (lastFrame) {
                            frames[threadIndex].Add(time - *lastFrame);
                            frameList.push_back(
                                { .StartNs = *lastFrame,
                                  .DurationNs = time - *lastFrame });
                        }
                        lastFrame = time;
                        break;
                    }
                    case ERecordKind::FlowSend:
                        m_flowSends[{ record.Module, record.Id }] = {
                            threadIndex, toTime(record.Start)
                        };
                        ++m_flowSent[record.Module];
                        break;
                    case ERecordKind::FlowReceive:
                        m_flowReceives.push_back(
                            { .Module = record.Module,
                              .Id = record.Id,
                              .Thread = threadIndex,
                              .Time = toTime(record.Start) });
                        break;
                    case ERecordKind::CpuTime:
                    case ERecordKind::ContextSwitches:
                        break;
                    }
                }

                assignHoldingScopes(threadIndex, records);

                if (!frameList.empty()) {
                    std::ranges::sort(frameList, std::greater {},
                                      &Frame::DurationNs);
                    frameList.resize(std::min(frameList.size(), SlowestFrames));
                    m_result.Frames.push_back(
                        { .Thread = threadIndex,
                          .Frames = DurationStats::From(frames[threadIndex]),
                          .Slowest = std::move(frameList) });
                }
            }

            [[nodiscard]] static std::optional<Usage>
            findUsage(std::span<const CapturedRecord> records, std::size_t i)
            {
                const auto module = records[i].Module;
                const auto matches = [&](std::size_t index, ERecordKind kind) {
                    return records[index].Kind == kind &&
                           records[index].Module == module;
                };

                Usage usage;
                std::size_t cpu = 0;
                if (i >= 2 && matches(i - 1, ERecordKind::ContextSwitches) &&
                    matches(i - 2, ERecordKind::CpuTime)) {
                    usage.Switches = { records[i - 1].Start,
                                       records[i - 1].End };
                    cpu = i - 2;
                } else if (i >= 1 && matches(i - 1, ERecordKind::CpuTime)) {
                    cpu = i - 1;
                } else {
                    return std::nullopt;
                }

                const auto& record = records[cpu];
                usage.CpuNs =
                    record.End >= record.Start
                        ? static_cast<double>(record.End - record.Start)
                        : 0.0;
                return usage;
            }

            void addScope(uint32_t thread,
                          std::span<const CapturedRecord> records,
                          std::size_t i, const ScopeTimes& times)
            {
                const auto usage = findUsage(records, i);

                if (usage)
                    ++m_result.CpuMeasurements;

                for (const uint32_t key : { thread, AllThreads }) {
                    auto& scope = m_scopes[{ records[i].Module, key }];
                    scope.Inclusive.Add(times.Duration);
                    scope.Stats.SelfNs += times.Self;
                    scope.Stats.BlockedNs += times.Blocked;
                    scope.Stats.WaitingNs += times.Waiting;

                    if (usage) {
                        const double cpu =
                            std::min(usage->CpuNs, times.Duration);
                        ++scope.Stats.CpuMeasured;
                        scope.Stats.CpuNs += cpu;
                        scope.Stats.OffCpuNs += times.Duration - cpu;
                        if (usage->Switches) {
                            scope.Stats.VoluntarySwitches +=
                                usage->Switches->first;
                            scope.Stats.InvoluntarySwitches +=
                                usage->Switches->second;
                        }
                    }
                }
            }

            void addNode(uint32_t node, const ScopeTimes& times)
            {
                auto& callNode = m_result.CallTree[node];
                ++callNode.Count;
                callNode.TotalNs += times.Duration;
                callNode.SelfNs += times.Self;
            }

            void assignHoldingScopes(uint32_t thread,
                                     std::span<const CapturedRecord> records)
            {
                struct Interval
                {
                    double Start;
                    double End;
                    uint32_t Module;
                };
                std::vector<Interval> scopes;
                for (const auto& record : records) {
                    if (record.Kind == ERecordKind::Scope)
                        scopes.push_back({ .Start = toTime(record.Start),
                                           .End = toTime(record.End),
                                           .Module = record.Module });
                }

                std::ranges::sort(scopes, [](const auto& a, const auto& b) {
                    return std::tie(a.Start, b.End) < std::tie(b.Start, a.End);
                });

                std::vector<HoldInterval*> holds;
                for (auto& [module, lock] : m_locks) {
                    for (auto& hold : lock.Holds) {
                        if (hold.Thread == thread && hold.Scope == NoModule)
                            holds.push_back(&hold);
                    }
                }
                std::ranges::sort(holds, {}, &HoldInterval::Start);

                std::vector<const Interval*> open;
                std::size_t next = 0;
                for (auto* hold : holds) {
                    while (next < scopes.size() &&
                           scopes[next].Start <= hold->Start)
                        open.push_back(&scopes[next++]);
                    while (!open.empty() && open.back()->End < hold->Start)
                        open.pop_back();

                    for (const auto* scope : std::views::reverse(open)) {
                        if (scope->End >= hold->Start) {
                            hold->Scope = scope->Module;
                            break;
                        }
                    }
                }
            }

            void finishScopes()
            {
                for (auto& [key, scope] : m_scopes) {
                    scope.Stats.Module = key.first;
                    scope.Stats.Thread = key.second;
                    scope.Stats.Inclusive =
                        DurationStats::From(scope.Inclusive);
                    m_result.Scopes.push_back(scope.Stats);
                }

                std::ranges::stable_sort(m_result.Scopes, std::greater {},
                                         &ScopeStats::SelfNs);
            }

            void finishLocks()
            {
                for (auto& [module, lock] : m_locks) {
                    LockStats stats {
                        .Module = module,
                        .Hold = DurationStats::From(lock.Hold),
                        .SharedHold = DurationStats::From(lock.SharedHold),
                        .Wait = DurationStats::From(lock.Wait),
                        .ConditionWait = DurationStats::From(lock.ConditionWait)
                    };

                    std::ranges::sort(lock.Holds, {}, &HoldInterval::End);
                    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Blocker>
                        blockers;

                    for (const auto& wait : lock.Waits) {
                        auto it = std::ranges::upper_bound(
                            lock.Holds, wait.End, {}, &HoldInterval::End);
                        for (int steps = 0; it != lock.Holds.begin() &&
                                            steps < MaxHolderSearch;
                             ++steps) {
                            --it;
                            if (it->End < wait.Start)
                                break;
                            if (it->Thread == wait.Thread)
                                continue;

                            auto& blocker = blockers[{ wait.Thread, it->Thread,
                                                       it->Scope }];
                            blocker.WaitingThread = wait.Thread;
                            blocker.HoldingThread = it->Thread;
                            blocker.HoldingScope = it->Scope;
                            ++blocker.Count;
                            blocker.WaitNs += wait.End - wait.Start;
                            break;
                        }
                    }

                    for (const auto& [key, blocker] : blockers)
                        stats.Blockers.push_back(blocker);
                    std::ranges::sort(stats.Blockers, std::greater {},
                                      &Blocker::WaitNs);
                    if (stats.Blockers.size() > MaxBlockers)
                        stats.Blockers.resize(MaxBlockers);

                    m_result.Locks.push_back(std::move(stats));
                }

                std::ranges::sort(
                    m_result.Locks, [](const auto& a, const auto& b) {
                        return a.Wait.TotalNs + a.ConditionWait.TotalNs >
                               b.Wait.TotalNs + b.ConditionWait.TotalNs;
                    });
            }

            void finishFlows()
            {
                std::map<uint32_t, std::pair<Histogram, uint64_t>> flows;
                for (const auto& [module, sent] : m_flowSent)
                    flows[module];

                for (const auto& receive : m_flowReceives) {
                    const auto it =
                        m_flowSends.find({ receive.Module, receive.Id });
                    if (it == m_flowSends.end())
                        continue;

                    auto& [latency, otherThread] = flows[receive.Module];
                    latency.Add(receive.Time - it->second.second);
                    if (receive.Thread != it->second.first)
                        ++otherThread;
                }

                for (const auto& [module, flow] : flows) {
                    m_result.Flows.push_back(
                        { .Module = module,
                          .Sent = m_flowSent[module],
                          .Latency = DurationStats::From(flow.first),
                          .OtherThread = flow.second });
                }
            }

            void finishCounters()
            {
                for (auto& [module, values] : m_counters) {
                    std::ranges::sort(values, {},
                                      &std::pair<uint64_t, double>::first);

                    CounterStats stats { .Module = module,
                                         .Count = values.size(),
                                         .Min = values.front().second,
                                         .Max = values.front().second,
                                         .Last = values.back().second };
                    double sum = 0.0;
                    for (const auto& [time, value] : values) {
                        stats.Min = std::min(stats.Min, value);
                        stats.Max = std::max(stats.Max, value);
                        sum += value;
                    }
                    stats.Mean = sum / static_cast<double>(values.size());
                    m_result.Counters.push_back(stats);
                }
            }

            struct Receive
            {
                uint32_t Module;
                uint32_t Id;
                uint32_t Thread;
                double Time;
            };

            const Capture& m_capture;
            Time::TickConverter m_converter;
            Analysis m_result;

            std::unordered_map<uint64_t, uint32_t> m_nodes;
            std::map<std::pair<uint32_t, uint32_t>, ScopeAccumulator> m_scopes;
            std::map<uint32_t, LockAccumulator> m_locks;
            std::map<uint32_t, std::vector<std::pair<uint64_t, double>>>
                m_counters;
            std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, double>>
                m_flowSends;
            std::map<uint32_t, uint64_t> m_flowSent;
            std::vector<Receive> m_flowReceives;
        };
    } // namespace

    Analysis Analyze(const Capture& capture)
    {
        return Analyzer(capture).Run();
    }
} // namespace Utils::Benchmark
