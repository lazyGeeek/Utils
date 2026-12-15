#pragma once

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace Utils::Benchmark
{
    namespace Detail
    {
        void UseAddress(const volatile void* address) noexcept;
    } // namespace Detail

    template <class T>
    void DoNotOptimize(const T& value) noexcept
    {
#if defined(_MSC_VER) && !defined(__clang__)
        Detail::UseAddress(&value);
        _ReadWriteBarrier();
#else
        asm volatile("" : : "r,m"(value) : "memory");
#endif
    }

    template <class T>
    void DoNotOptimize(T& value) noexcept
    {
#if defined(_MSC_VER) && !defined(__clang__)
        Detail::UseAddress(&value);
        _ReadWriteBarrier();
#else
        asm volatile("" : "+r,m"(value) : : "memory");
#endif
    }

    inline void ClobberMemory() noexcept
    {
#if defined(_MSC_VER) && !defined(__clang__)
        _ReadWriteBarrier();
#else
        asm volatile("" : : : "memory");
#endif
    }

    struct RunnerSettings
    {
        std::size_t Samples = 30;
        std::size_t WarmupSamples = 3;
        std::chrono::nanoseconds MinSampleTime =
            std::chrono::milliseconds { 1 };
    };

    struct RunResult
    {
        std::string Name {};
        uint64_t IterationsPerSample = 0;
        double MedianNs = 0.0;
        double MadNs = 0.0;
        double MinNs = 0.0;
        double MaxNs = 0.0;
        double MeanNs = 0.0;
        std::vector<double> SampleNs {};
    };

    class Runner
    {
    public:
        explicit Runner(const RunnerSettings& settings = {});

        template <std::invocable Function>
        const RunResult& Run(std::string_view name, Function&& function)
        {
            const auto measure = [&](uint64_t iterations) {
                const auto begin = Clock::now();
                for (uint64_t i = 0; i < iterations; ++i) {
                    if constexpr (std::is_void_v<
                                      std::invoke_result_t<Function&>>)
                        std::invoke(function);
                    else
                        DoNotOptimize(std::invoke(function));
                }
                return Clock::now() - begin;
            };

            measure(1);

            uint64_t iterations = 1;
            while (iterations < MaxIterations) {
                auto time = measure(iterations);
                if (time >= m_settings.MinSampleTime) {
                    time = measure(iterations);
                    if (time >= m_settings.MinSampleTime)
                        break;
                }
                iterations = nextIterations(iterations, time);
            }

            for (std::size_t i = 0; i < m_settings.WarmupSamples; ++i)
                measure(iterations);

            std::vector<double> samples;
            samples.reserve(m_settings.Samples);
            for (std::size_t i = 0; i < m_settings.Samples; ++i) {
                const std::chrono::duration<double, std::nano> time =
                    measure(iterations);
                samples.push_back(time.count() /
                                  static_cast<double>(iterations));
            }

            return add(name, iterations, std::move(samples));
        }

        [[nodiscard]] std::span<const RunResult> GetResults() const noexcept
        {
            return m_results;
        }

        void WriteTable(std::ostream& out) const;
        [[nodiscard]] bool WriteCsv(const std::filesystem::path& path) const;

    private:
        using Clock = std::chrono::steady_clock;
        static constexpr uint64_t MaxIterations = uint64_t { 1 } << 40U;

        [[nodiscard]] uint64_t nextIterations(uint64_t iterations,
                                              Clock::duration time) const;
        const RunResult& add(std::string_view name, uint64_t iterations,
                             std::vector<double> samples);

        RunnerSettings m_settings;
        std::vector<RunResult> m_results;
    };
} // namespace Utils::Benchmark
