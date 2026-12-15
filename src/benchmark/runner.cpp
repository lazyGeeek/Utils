#include "utils/benchmark/runner.hpp"
#include "utils/benchmark/reports.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <numeric>
#include <utility>

namespace Utils::Benchmark
{
    namespace
    {
        double Median(std::vector<double> values)
        {
            std::ranges::sort(values);
            const auto middle = values.size() / 2;
            return values.size() % 2 != 0
                       ? values[middle]
                       : (values[middle - 1] + values[middle]) / 2.0;
        }
    } // namespace

    void Detail::UseAddress(const volatile void* /*address*/) noexcept
    { }

    Runner::Runner(const RunnerSettings& settings) : m_settings { settings }
    {
        m_settings.Samples = std::max<std::size_t>(m_settings.Samples, 1);
    }

    uint64_t Runner::nextIterations(uint64_t iterations,
                                    Clock::duration time) const
    {
        constexpr double Margin = 1.2;
        constexpr double MaxGrowth = 10.0;

        const double ratio =
            time.count() > 0
                ? Margin *
                      static_cast<double>(m_settings.MinSampleTime.count()) /
                      static_cast<double>(
                          std::chrono::duration_cast<std::chrono::nanoseconds>(
                              time)
                              .count())
                : MaxGrowth;
        const double growth = std::clamp(ratio, 2.0, MaxGrowth);
        return std::min(MaxIterations,
                        static_cast<uint64_t>(std::ceil(
                            static_cast<double>(iterations) * growth)));
    }

    const RunResult& Runner::add(std::string_view name, uint64_t iterations,
                                 std::vector<double> samples)
    {
        RunResult result { .Name = std::string(name),
                           .IterationsPerSample = iterations };

        result.MedianNs = Median(samples);
        std::vector<double> deviations;
        deviations.reserve(samples.size());
        for (const double sample : samples)
            deviations.push_back(std::abs(sample - result.MedianNs));
        result.MadNs = Median(std::move(deviations));

        const auto [min, max] = std::ranges::minmax(samples);
        result.MinNs = min;
        result.MaxNs = max;
        result.MeanNs = std::accumulate(samples.begin(), samples.end(), 0.0) /
                        static_cast<double>(samples.size());
        result.SampleNs = std::move(samples);

        m_results.push_back(std::move(result));
        return m_results.back();
    }

    void Runner::WriteTable(std::ostream& out) const
    {
        std::size_t width = 4;

        for (const auto& result : m_results)
            width = std::max(width, result.Name.size());

        out << std::format("{:<{}}  {:>12}  {:>12}  {:>12}  {:>12}\n", "Name",
                           width, "Median", "MAD", "Min", "Iterations");

        for (const auto& result : m_results) {
            out << std::format(
                "{:<{}}  {:>12}  {:>12}  {:>12}  {:>12}\n", result.Name, width,
                FormatDuration(result.MedianNs), FormatDuration(result.MadNs),
                FormatDuration(result.MinNs), result.IterationsPerSample);
        }
    }

    bool Runner::WriteCsv(const std::filesystem::path& path) const
    {
        std::ofstream file(path, std::ios::trunc);

        if (!file)
            return false;

        file << "name,iterations_per_sample,samples,median_ns,mad_ns,min_ns,"
                "max_ns,mean_ns\n";

        for (const auto& result : m_results) {
            std::string name = result.Name;
            if (name.find_first_of(",\"\n\r") != std::string::npos) {
                std::string quoted(1, '"');
                for (const char c : name) {
                    if (c == '"')
                        quoted += '"';
                    quoted += c;
                }
                name = quoted + '"';
            }

            file << std::format("{},{},{},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f}\n",
                                name, result.IterationsPerSample,
                                result.SampleNs.size(), result.MedianNs,
                                result.MadNs, result.MinNs, result.MaxNs,
                                result.MeanNs);
        }

        file.close();

        return !file.fail();
    }
} // namespace Utils::Benchmark
