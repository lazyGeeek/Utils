#include "utils/benchmark/capture.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Utils::Benchmark
{
    namespace
    {
        constexpr std::array<char, 8> Magic { 'U', 'T', 'B', 'E',
                                              'N', 'C', 'H', '\0' };
        constexpr uint32_t Version = 2;
        constexpr uint32_t ByteOrderMark = 0x01020304;

        enum class EBlock : uint8_t
        {
            Session = 1,
            Module = 2,
            Records = 3,
            Clock = 4,
            End = 5,
        };

        constexpr auto ClockSampleInterval = std::chrono::milliseconds { 100 };

        template <class T>
            requires std::is_trivially_copyable_v<T>
        void Put(std::string& out, const T& value)
        {
            const auto bytes =
                std::bit_cast<std::array<char, sizeof(T)>>(value);
            out.append(bytes.data(), bytes.size());
        }

        void PutString(std::string& out, std::string_view text)
        {
            Put(out, static_cast<uint32_t>(text.size()));
            out.append(text);
        }

        void PutClock(std::string& out, const Time::ClockSample& sample)
        {
            Put(out, sample.Ticks);
            Put(out, static_cast<int64_t>(
                         std::chrono::duration_cast<std::chrono::nanoseconds>(
                             sample.Time.time_since_epoch())
                             .count()));
        }

        constexpr std::size_t RecordSize = 8 + 8 + 4 + 4 + 2 + 1;

        class Reader
        {
        public:
            explicit Reader(std::string_view data) : m_data { data }
            { }

            [[nodiscard]] std::size_t GetRemaining() const noexcept
            {
                return m_data.size();
            }

            template <class T>
                requires std::is_trivially_copyable_v<T>
            [[nodiscard]] std::optional<T> Get()
            {
                if (m_data.size() < sizeof(T))
                    return std::nullopt;

                std::array<char, sizeof(T)> bytes {};
                std::ranges::copy_n(m_data.begin(), sizeof(T), bytes.begin());
                m_data.remove_prefix(sizeof(T));
                return std::bit_cast<T>(bytes);
            }

            [[nodiscard]] std::optional<std::string_view>
            GetBytes(std::size_t size)
            {
                if (m_data.size() < size)
                    return std::nullopt;

                const auto bytes = m_data.substr(0, size);
                m_data.remove_prefix(size);
                return bytes;
            }

            [[nodiscard]] std::optional<std::string> GetString()
            {
                const auto size = Get<uint32_t>();
                if (!size)
                    return std::nullopt;

                const auto bytes = GetBytes(*size);
                if (!bytes)
                    return std::nullopt;
                return std::string(*bytes);
            }

            [[nodiscard]] std::optional<Time::ClockSample> GetClock()
            {
                const auto ticks = Get<uint64_t>();
                const auto time = Get<int64_t>();
                if (!ticks || !time)
                    return std::nullopt;

                return Time::ClockSample {
                    .Ticks = *ticks,
                    .Time = Time::SteadyClock::time_point(
                        std::chrono::duration_cast<Time::SteadyClock::duration>(
                            std::chrono::nanoseconds(*time)))
                };
            }

        private:
            std::string_view m_data;
        };
    } // namespace

    CapturedThread& Capture::GetThread(uint32_t index)
    {
        if (Threads.size() <= index) {
            const auto first = static_cast<uint32_t>(Threads.size());

            Threads.resize(static_cast<std::size_t>(index) + 1);
            for (std::size_t i = first; i < Threads.size(); ++i)
                Threads[i].Info.Index = static_cast<uint32_t>(i);
        }

        return Threads[index];
    }

    std::pair<uint32_t, bool> ModuleTable::Add(const ModuleInfo& module)
    {
        const auto [it, added] = m_indices.try_emplace(
            &module, static_cast<uint32_t>(m_indices.size()));
        return { it->second, added };
    }

    CapturedModule ToCapturedModule(const ModuleInfo& module)
    {
        return { .Name = module.Name,
                 .File = module.Location.file_name(),
                 .Function = module.Location.function_name(),
                 .Line = module.Location.line(),
                 .Kind = module.Kind,
                 .MeasureCpuTime = module.MeasureCpuTime };
    }

    void MemoryCaptureSink::Begin(const SessionInfo& session)
    {
        m_capture = {};
        m_modules = {};
        m_capture.Session = session;
        m_capture.End = session.Start;
    }

    void MemoryCaptureSink::Write(uint32_t threadIndex,
                                  std::span<const Record> records)
    {
        auto& thread = m_capture.GetThread(threadIndex);

        for (const auto& record : records) {
            const auto [module, added] = m_modules.Add(*record.Module);
            if (added)
                m_capture.Modules.push_back(ToCapturedModule(*record.Module));

            thread.Records.push_back({ .Start = record.Start,
                                       .End = record.End,
                                       .Module = module,
                                       .Id = record.Id,
                                       .Depth = record.Depth,
                                       .Kind = record.Kind });
        }
    }

    void MemoryCaptureSink::End(const Time::ClockSample& end,
                                std::span<const ThreadInfo> threads)
    {
        m_capture.End = end;
        m_capture.Complete = true;

        for (const auto& info : threads)
            m_capture.GetThread(info.Index).Info = info;
    }

    CaptureFileSink::CaptureFileSink(const std::filesystem::path& path)
        // NOLINTNEXTLINE(bugprone-signed-bitwise): openmode is int on MSVC.
        : m_file { path, std::ios::binary | std::ios::trunc }
    {
        std::string header(Magic.data(), Magic.size());
        Put(header, Version);
        Put(header, ByteOrderMark);
        m_file.write(header.data(),
                     static_cast<std::streamsize>(header.size()));
        m_failed = !m_file;
    }

    bool CaptureFileSink::IsOpen() const
    {
        return m_file.is_open();
    }

    void CaptureFileSink::writeBlock(uint32_t type, const std::string& payload)
    {
        if (m_failed)
            return;

        std::string header;
        Put(header, type);
        Put(header, static_cast<uint32_t>(payload.size()));
        m_file.write(header.data(),
                     static_cast<std::streamsize>(header.size()));
        m_file.write(payload.data(),
                     static_cast<std::streamsize>(payload.size()));
        m_failed = !m_file;
    }

    void CaptureFileSink::writeClockSample()
    {
        m_payload.clear();
        PutClock(m_payload, Time::ClockSample::Take());
        writeBlock(std::to_underlying(EBlock::Clock), m_payload);
        m_lastClockSample = std::chrono::steady_clock::now();
    }

    void CaptureFileSink::Begin(const SessionInfo& session)
    {
        m_payload.clear();
        PutClock(m_payload, session.Start);
        Put(m_payload, session.MeasurementCostNs);
        Put(m_payload, session.CpuMeasurementCostNs);
        Put(m_payload, static_cast<uint8_t>(session.InvariantClock));
        Put(m_payload, static_cast<uint8_t>(session.HypervisorPresent));
        Put(m_payload, static_cast<uint8_t>(session.OptimizedLibrary));
        writeBlock(std::to_underlying(EBlock::Session), m_payload);
        m_lastClockSample = std::chrono::steady_clock::now();
        m_file.flush();
    }

    void CaptureFileSink::Write(uint32_t threadIndex,
                                std::span<const Record> records)
    {
        if (m_failed)
            return;

        for (const auto& record : records) {
            const auto [index, added] = m_modules.Add(*record.Module);
            if (!added)
                continue;

            const auto module = ToCapturedModule(*record.Module);
            m_payload.clear();
            Put(m_payload, index);
            Put(m_payload, std::to_underlying(module.Kind));
            Put(m_payload, static_cast<uint8_t>(module.MeasureCpuTime));
            Put(m_payload, module.Line);
            PutString(m_payload, module.Name);
            PutString(m_payload, module.File);
            PutString(m_payload, module.Function);
            writeBlock(std::to_underlying(EBlock::Module), m_payload);
        }

        m_payload.clear();
        Put(m_payload, threadIndex);
        Put(m_payload, static_cast<uint32_t>(records.size()));

        for (const auto& record : records) {
            Put(m_payload, record.Start);
            Put(m_payload, record.End);
            Put(m_payload, m_modules.Add(*record.Module).first);
            Put(m_payload, record.Id);
            Put(m_payload, record.Depth);
            Put(m_payload, std::to_underlying(record.Kind));
        }

        writeBlock(std::to_underlying(EBlock::Records), m_payload);

        if (std::chrono::steady_clock::now() - m_lastClockSample >=
            ClockSampleInterval) {
            writeClockSample();
            m_file.flush();
        }

        m_failed = m_failed || !m_file;
    }

    void CaptureFileSink::End(const Time::ClockSample& end,
                              std::span<const ThreadInfo> threads)
    {
        m_payload.clear();
        PutClock(m_payload, end);
        Put(m_payload, static_cast<uint32_t>(threads.size()));
        for (const auto& thread : threads) {
            Put(m_payload, thread.Index);
            Put(m_payload, thread.Id);
            Put(m_payload, thread.DroppedRecords);
            PutString(m_payload, thread.Name);
        }
        writeBlock(std::to_underlying(EBlock::End), m_payload);

        m_file.close();
        m_failed = m_failed || !m_file;
    }

    namespace
    {
        bool ReadBlock(uint32_t type, Reader block, Capture& capture,
                       std::optional<Time::ClockSample>& lastClock)
        {
            switch (static_cast<EBlock>(type)) {
            case EBlock::Session: {
                const auto start = block.GetClock();
                const auto cost = block.Get<double>();
                const auto cpuCost = block.Get<double>();
                const auto invariant = block.Get<uint8_t>();
                const auto hypervisor = block.Get<uint8_t>();
                const auto optimized = block.Get<uint8_t>();
                if (!start || !cost || !cpuCost || !invariant || !hypervisor ||
                    !optimized)
                    return false;

                capture.Session = { .Start = *start,
                                    .MeasurementCostNs = *cost,
                                    .CpuMeasurementCostNs = *cpuCost,
                                    .InvariantClock = *invariant != 0,
                                    .HypervisorPresent = *hypervisor != 0,
                                    .OptimizedLibrary = *optimized != 0 };
                return true;
            }
            case EBlock::Module: {
                const auto index = block.Get<uint32_t>();
                const auto kind = block.Get<uint8_t>();
                const auto cpu = block.Get<uint8_t>();
                const auto line = block.Get<uint32_t>();
                auto name = block.GetString();
                auto file = block.GetString();
                auto function = block.GetString();

                if (!index || !kind || !cpu || !line || !name || !file ||
                    !function || *index > capture.Modules.size())
                    return false;

                if (capture.Modules.size() <= *index)
                    capture.Modules.resize(*index + 1);
                capture.Modules[*index] = { .Name = std::move(*name),
                                            .File = std::move(*file),
                                            .Function = std::move(*function),
                                            .Line = *line,
                                            .Kind =
                                                static_cast<EModuleKind>(*kind),
                                            .MeasureCpuTime = *cpu != 0 };
                return true;
            }
            case EBlock::Records: {
                const auto thread = block.Get<uint32_t>();
                const auto count = block.Get<uint32_t>();
                if (!thread || !count || *thread > capture.Threads.size() ||
                    *count > block.GetRemaining() / RecordSize)
                    return false;

                auto& records = capture.GetThread(*thread).Records;
                for (uint32_t i = 0; i < *count; ++i) {
                    const auto start = block.Get<uint64_t>();
                    const auto end = block.Get<uint64_t>();
                    const auto module = block.Get<uint32_t>();
                    const auto id = block.Get<uint32_t>();
                    const auto depth = block.Get<uint16_t>();
                    const auto kind = block.Get<uint8_t>();
                    if (!start || !end || !module || !id || !depth || !kind)
                        return false;

                    records.push_back(
                        { .Start = *start,
                          .End = *end,
                          .Module = *module,
                          .Id = *id,
                          .Depth = *depth,
                          .Kind = static_cast<ERecordKind>(*kind) });
                }
                return true;
            }
            case EBlock::Clock: {
                lastClock = block.GetClock();
                return lastClock.has_value();
            }
            case EBlock::End: {
                const auto end = block.GetClock();
                const auto count = block.Get<uint32_t>();
                if (!end || !count)
                    return false;

                for (uint32_t i = 0; i < *count; ++i) {
                    const auto index = block.Get<uint32_t>();
                    const auto id = block.Get<uint64_t>();
                    const auto dropped = block.Get<uint64_t>();
                    auto name = block.GetString();
                    if (!index || !id || !dropped || !name ||
                        *index > capture.Threads.size())
                        return false;

                    capture.GetThread(*index).Info = { .Index = *index,
                                                       .Id = *id,
                                                       .Name = std::move(*name),
                                                       .DroppedRecords =
                                                           *dropped };
                }

                lastClock = end;
                capture.Complete = true;
                return true;
            }
            default:
                return true;
            }
        }
    } // namespace

    std::expected<Capture, ECaptureError>
    LoadCapture(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);

        if (!file)
            return std::unexpected(ECaptureError::CannotOpen);

        const std::string data { std::istreambuf_iterator<char>(file),
                                 std::istreambuf_iterator<char>() };
        Reader reader(data);

        const auto magic = reader.GetBytes(Magic.size());
        const auto version = reader.Get<uint32_t>();
        const auto mark = reader.Get<uint32_t>();
        if (!magic || *magic != std::string_view(Magic.data(), Magic.size()) ||
            !version || !mark || *mark != ByteOrderMark)
            return std::unexpected(ECaptureError::NotACapture);
        if (*version != Version)
            return std::unexpected(ECaptureError::UnsupportedVersion);

        Capture capture;
        bool hasSession = false;
        std::optional<Time::ClockSample> lastClock;

        while (true) {
            const auto type = reader.Get<uint32_t>();
            const auto size = reader.Get<uint32_t>();
            if (!type || !size)
                break;

            const auto payload = reader.GetBytes(*size);
            if (!payload ||
                !ReadBlock(*type, Reader(*payload), capture, lastClock))
                break;

            hasSession =
                hasSession || *type == std::to_underlying(EBlock::Session);
        }

        if (!hasSession || !lastClock ||
            lastClock->Ticks <= capture.Session.Start.Ticks ||
            lastClock->Time <= capture.Session.Start.Time)
            return std::unexpected(ECaptureError::TooShort);

        capture.End = *lastClock;
        return capture;
    }
} // namespace Utils::Benchmark
