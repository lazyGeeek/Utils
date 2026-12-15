#include "utils/threading/thread_name.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>

#include <array>
#include <cstddef>
#endif

namespace Utils::Threading
{
#if defined(_WIN32)
    bool SetCurrentThreadName(std::string_view name)
    {
        // The length is passed explicitly, so name needs no terminator.
        // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
        const char* const data = name.data();
        const int length = static_cast<int>(name.size());
        const int size =
            MultiByteToWideChar(CP_UTF8, 0, data, length, nullptr, 0);
        std::wstring wide(static_cast<std::size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, data, length, wide.data(), size);

        return SUCCEEDED(
            SetThreadDescription(GetCurrentThread(), wide.c_str()));
    }

    std::string GetCurrentThreadName()
    {
        PWSTR wide = nullptr;
        if (FAILED(GetThreadDescription(GetCurrentThread(), &wide)))
            return {};

        // The size includes the terminating null character.
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0,
                                             nullptr, nullptr);
        std::string name(static_cast<std::size_t>(size > 0 ? size : 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, name.data(), size, nullptr,
                            nullptr);
        LocalFree(wide);

        name.pop_back();
        return name;
    }
#else
    bool SetCurrentThreadName(std::string_view name)
    {
#if defined(__APPLE__)
        constexpr std::size_t MaxLength = 63;
#else
        constexpr std::size_t MaxLength = 15;
#endif
        if (name.size() > MaxLength) {
            // Don't cut a UTF-8 character in half: continuation bytes start
            // with the bits 10.
            std::size_t length = MaxLength;
            while (length > 0 &&
                   (static_cast<unsigned char>(name[length]) & 0xC0U) == 0x80U)
                --length;
            name = name.substr(0, length);
        }

        const std::string terminated(name);
#if defined(__APPLE__)
        return pthread_setname_np(terminated.c_str()) == 0;
#else
        return pthread_setname_np(pthread_self(), terminated.c_str()) == 0;
#endif
    }

    std::string GetCurrentThreadName()
    {
        std::array<char, 64> name {};
        if (pthread_getname_np(pthread_self(), name.data(), name.size()) != 0)
            return {};
        return name.data();
    }
#endif
} // namespace Utils::Threading
