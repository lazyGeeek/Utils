#pragma once

#include <cstdint>

namespace Utils::Threading
{
    [[nodiscard]] uint64_t GetCurrentThreadId() noexcept;
} // namespace Utils::Threading
