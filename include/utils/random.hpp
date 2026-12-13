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
        // The standard does not allow bool or 8-bit types here.
        using DistType = std::conditional_t<sizeof(T) == 1, int, T>;
        std::uniform_int_distribution<DistType> dist(min, max);
        return static_cast<T>(dist(rng));
    }
} // namespace Utils

