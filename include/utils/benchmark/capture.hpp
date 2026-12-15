#pragma once

#include "utils/benchmark/capture_sink.hpp"
#include "utils/benchmark/record.hpp"
#include "utils/time/tick_clock.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Utils::Benchmark
{
    struct CapturedModule
    {
        std::string Name {};
        std::string File {};
        std::string Function {};
        uint32_t Line = 0;
        EModuleKind Kind = EModuleKind::Scope;
        bool MeasureCpuTime = false;
    };

    struct CapturedRecord
    {
        uint64_t Start = 0;
        uint64_t End = 0;
        uint32_t Module = 0;
        uint32_t Id = 0;
        uint16_t Depth = 0;
        ERecordKind Kind = ERecordKind::Scope;
    };

    struct CapturedThread
    {
        ThreadInfo Info {};
        std::vector<CapturedRecord> Records {};
    };

    struct Capture
    {
        SessionInfo Session {};
        Time::ClockSample End {};
        bool Complete = false;

        std::vector<CapturedModule> Modules {};
        std::vector<CapturedThread> Threads {};

        CapturedThread& GetThread(uint32_t index);
    };

    class ModuleTable
    {
    public:
        std::pair<uint32_t, bool> Add(const ModuleInfo& module);

    private:
        std::unordered_map<const ModuleInfo*, uint32_t> m_indices;
    };

    [[nodiscard]] CapturedModule ToCapturedModule(const ModuleInfo& module);

    class MemoryCaptureSink : public ICaptureSink
    {
    public:
        void Begin(const SessionInfo& session) override;
        void Write(uint32_t threadIndex,
                   std::span<const Record> records) override;
        void End(const Time::ClockSample& end,
                 std::span<const ThreadInfo> threads) override;

        [[nodiscard]] const Capture& GetCapture() const noexcept
        {
            return m_capture;
        }

    private:
        Capture m_capture;
        ModuleTable m_modules;
    };

    class CaptureFileSink : public ICaptureSink
    {
    public:
        explicit CaptureFileSink(const std::filesystem::path& path);

        [[nodiscard]] bool IsOpen() const;
        [[nodiscard]] bool HasFailed() const noexcept
        {
            return m_failed;
        }

        void Begin(const SessionInfo& session) override;
        void Write(uint32_t threadIndex,
                   std::span<const Record> records) override;
        void End(const Time::ClockSample& end,
                 std::span<const ThreadInfo> threads) override;

    private:
        void writeBlock(uint32_t type, const std::string& payload);
        void writeClockSample();

        std::ofstream m_file;
        ModuleTable m_modules;
        std::string m_payload;
        std::chrono::steady_clock::time_point m_lastClockSample;
        bool m_failed = false;
    };

    enum class ECaptureError : uint8_t
    {
        CannotOpen,
        NotACapture,
        UnsupportedVersion,
        TooShort,
    };

    [[nodiscard]] std::expected<Capture, ECaptureError>
    LoadCapture(const std::filesystem::path& path);
} // namespace Utils::Benchmark

