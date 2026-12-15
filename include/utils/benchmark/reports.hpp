#pragma once

#include "utils/benchmark/analysis.hpp"
#include "utils/benchmark/capture.hpp"

#include <ostream>
#include <string>

namespace Utils::Benchmark
{
    [[nodiscard]] std::string FormatDuration(double nanoseconds);

    void WriteSummary(std::ostream& out, const Capture& capture,
                      const Analysis& analysis);

    void WriteCsv(std::ostream& out, const Capture& capture,
                  const Analysis& analysis);

    void WriteTrace(std::ostream& out, const Capture& capture);
} // namespace Utils::Benchmark
