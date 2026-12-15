#pragma once

#include <string>
#include <string_view>

namespace Utils::Threading
{
    // Linux allows only 15 bytes, so a longer name is shortened there.
    bool SetCurrentThreadName(std::string_view name);

    // On Linux, a thread that was never named has the name of the program.
    [[nodiscard]] std::string GetCurrentThreadName();
} // namespace Utils::Threading
