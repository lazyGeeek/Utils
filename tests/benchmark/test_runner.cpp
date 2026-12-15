#include "benchmark_test_helpers.hpp"
#include "utils/benchmark/runner.hpp"
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

namespace Utils::Benchmark
{
    using namespace std::chrono_literals;

    TEST(RunnerTest, RepeatsShortFunctionsToFillEachSample)
    {
        Runner runner({ .Samples = 5, .WarmupSamples = 1 });
        uint64_t value = 0;

        const auto& result = runner.Run("Add", [&] {
            value += 3;
            DoNotOptimize(value);
        });

        EXPECT_EQ(result.Name, "Add");
        EXPECT_EQ(result.SampleNs.size(), 5U);
        EXPECT_GT(result.IterationsPerSample, 1000U);
        EXPECT_GT(result.MedianNs, 0.0);
        EXPECT_LE(result.MinNs, result.MedianNs);
        EXPECT_LE(result.MedianNs, result.MaxNs);
        // Samples take about the minimum time. Later ones can be faster than
        // the one that chose the number of iterations.
        EXPECT_GE(result.MinNs *
                      static_cast<double>(result.IterationsPerSample),
                  0.5e6);
    }

    TEST(RunnerTest, MeasuresSlowFunctionsOncePerSample)
    {
        Runner runner({ .Samples = 3, .WarmupSamples = 0 });

        const auto& result =
            runner.Run("Sleep", [] { std::this_thread::sleep_for(2ms); });

        EXPECT_EQ(result.IterationsPerSample, 1U);
        EXPECT_GT(result.MedianNs, 1.9e6);
        EXPECT_LT(result.MadNs, result.MedianNs);
    }

    TEST(RunnerTest, KeepsTheResultsOfAllRuns)
    {
        Runner runner(
            { .Samples = 3, .WarmupSamples = 0, .MinSampleTime = 100us });
        runner.Run("First", [] { return 1; });
        runner.Run("Second, with comma", [] { return 2; });
        runner.Run("Third\rwith return", [] { return 3; });

        ASSERT_EQ(runner.GetResults().size(), 3U);

        std::ostringstream table;
        runner.WriteTable(table);
        EXPECT_NE(table.str().find("Second, with comma"), std::string::npos);

        const Testing::TempDirectory directory;
        const auto path = directory.GetPath() / "runs.csv";
        ASSERT_TRUE(runner.WriteCsv(path));
        std::ifstream file(path);
        std::stringstream content;
        content << file.rdbuf();
        EXPECT_NE(content.str().find("\"Second, with comma\","),
                  std::string::npos);
        EXPECT_NE(content.str().find("\"Third\rwith return\","),
                  std::string::npos);
    }
} // namespace Utils::Benchmark
