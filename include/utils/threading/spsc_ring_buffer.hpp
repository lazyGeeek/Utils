#pragma once

#include "utils/non_copyable.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace Utils::Threading
{
    // Data written by different threads must be this far apart. Otherwise the
    // threads slow each other down (false sharing). Not taken from the standard
    // library, because that value depends on compiler options, and all binaries
    // must agree on the layout.
    inline constexpr std::size_t CacheLineSize = 64;

    template <class T>
        requires(std::is_trivially_copyable_v<T> &&
                 std::is_default_constructible_v<T>)
    class SpscRingBuffer : public NonCopyable
    {
    public:
        explicit SpscRingBuffer(std::size_t capacity)
            : m_items(getItemCount(capacity)), m_data { m_items.data() },
              m_mask { m_items.size() - 1 }, m_limit { m_items.size() }
        { }

        [[nodiscard]] bool TryPush(const T& item) noexcept
        {
            const uint64_t head = m_head.load(std::memory_order_relaxed);

            if (head == m_limit) [[unlikely]] {
                m_limit =
                    m_tail.load(std::memory_order_acquire) + GetCapacity();
                if (head == m_limit)
                    return false;
            }

            m_data[head & m_mask] = item;
            m_head.store(head + 1, std::memory_order_release);
            return true;
        }

        template <std::invocable<std::span<const T>> Function>
        std::size_t Consume(Function&& function)
        {
            const uint64_t tail = m_tail.load(std::memory_order_relaxed);
            const uint64_t head = m_head.load(std::memory_order_acquire);

            const auto count = static_cast<std::size_t>(head - tail);

            if (count == 0)
                return 0;

            const auto begin = static_cast<std::size_t>(tail & m_mask);
            const auto first = std::min(count, GetCapacity() - begin);
            const std::span<const T> items { m_items };

            std::invoke(function, items.subspan(begin, first));

            if (first < count)
                std::invoke(function, items.first(count - first));

            m_tail.store(head, std::memory_order_release);
            return count;
        }

        [[nodiscard]] std::size_t GetCapacity() const noexcept
        {
            return static_cast<std::size_t>(m_mask) + 1;
        }

    private:
        [[nodiscard]] static std::size_t getItemCount(std::size_t capacity)
        {
            constexpr std::size_t Largest =
                std::bit_floor(std::numeric_limits<std::size_t>::max());
            if (capacity > Largest)
                throw std::length_error("SpscRingBuffer capacity is too large");
            return std::bit_ceil(std::max<std::size_t>(capacity, 1));
        }

        std::vector<T> m_items;
        T* m_data;
        uint64_t m_mask;

        alignas(CacheLineSize) std::atomic<uint64_t> m_head { 0 };
        uint64_t m_limit; // The producer's copy of m_tail + capacity.

        alignas(CacheLineSize) std::atomic<uint64_t> m_tail { 0 };
    };
} // namespace Utils::Threading
