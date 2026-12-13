#pragma once
#include <concepts>
#include <random>
#include <type_traits>

namespace Utils
{
    template <std::floating_point T>
    T GetRandom(T min, T max)
    {
        static thread_local std::mt19937 rng(std::random_device {}());
        std::uniform_real_distribution<T> dist(min, max);
        return dist(rng);
    }

    template <std::integral T>
    T GetRandom(T min, T max)
    {
        static thread_local std::mt19937 rng(std::random_device {}());

        // The standard allows only short, int, long, long long and their
        // unsigned versions here: not bool, character types or 8-bit types.
        using DistType = std::conditional_t<
            sizeof(T) <= sizeof(int),
            std::conditional_t<std::is_signed_v<T>, int, unsigned int>,
            std::conditional_t<std::is_signed_v<T>, long long,
                               unsigned long long>>;
        std::uniform_int_distribution<DistType> dist(min, max);
        return static_cast<T>(dist(rng));
    }
} // namespace Utils

