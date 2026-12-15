#pragma once

#include <cstdint>
#include <source_location>
#include <string>
#include <type_traits>

namespace Utils::Benchmark
{
    enum class ERecordKind : uint8_t
    {
        Scope,
        LockWait,
        LockHold,
        SharedLockWait,
        SharedLockHold,
        ConditionWait,
        CpuTime,
        ContextSwitches,
        Counter,
        Frame,
        FlowSend,
        FlowReceive,
    };

    enum class EModuleKind : uint8_t
    {
        Scope,
        Mutex,
        Counter,
        Flow,
        Frame,
    };

    struct ModuleInfo
    {
        std::string Name {};
        std::source_location Location {};
        EModuleKind Kind = EModuleKind::Scope;
        bool MeasureCpuTime = false;
    };

    struct Record
    {
        uint64_t Start = 0;
        uint64_t End = 0;
        const ModuleInfo* Module = nullptr;
        uint32_t Id = 0;
        uint16_t Depth = 0;
        ERecordKind Kind = ERecordKind::Scope;
        uint8_t Reserved = 0;
    };

    static_assert(std::is_trivially_copyable_v<Record>);
    static_assert(sizeof(void*) != 8 || sizeof(Record) == 32);

    [[nodiscard]] constexpr bool IsNested(ERecordKind kind) noexcept
    {
        return kind == ERecordKind::Scope || kind == ERecordKind::LockWait ||
               kind == ERecordKind::SharedLockWait ||
               kind == ERecordKind::ConditionWait;
    }
} // namespace Utils::Benchmark
