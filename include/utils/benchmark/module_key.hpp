#pragma once

namespace Utils::Benchmark
{
    class BenchmarkManager;

    class ModuleKey
    {
        friend class BenchmarkManager;
        ModuleKey() = default;
    };
} // namespace Utils::Benchmark
