#pragma once

#include "utils/benchmark/record.hpp"
#include "utils/non_copyable.hpp"
#include "utils/threading/spsc_ring_buffer.hpp"

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace Utils::Benchmark
{
    class ThreadRecorder : public NonCopyable
    {
    public:
        struct Settings
        {
            uint64_t ThreadId = 0;
            // In records, 1 MiB by default.
            std::size_t Capacity = 32'768;
        };

        explicit ThreadRecorder(const Settings& settings) noexcept
            : m_threadId { settings.ThreadId }, m_capacity { settings.Capacity }
        { }

        [[nodiscard]] static ThreadRecorder& GetCurrent() noexcept;
        [[nodiscard]] bool IsEnabled() const noexcept
        {
            return m_enabled.load(std::memory_order_relaxed);
        }

        void SetEnabled(bool enabled) noexcept
        {
            m_enabled.store(enabled, std::memory_order_relaxed);
        }

        [[nodiscard]] uint64_t GetThreadId() const noexcept
        {
            return m_threadId;
        }

        [[nodiscard]] uint64_t GetDroppedCount() const noexcept
        {
            return m_dropped.load(std::memory_order_relaxed);
        }

        void ResetDroppedCount() noexcept
        {
            m_dropped.store(0, std::memory_order_relaxed);
        }

        void SetCapacity(std::size_t capacity) noexcept
        {
            m_capacity.store(capacity, std::memory_order_relaxed);
        }

        [[nodiscard]] bool IsClosed() const noexcept
        {
            return m_closed.load(std::memory_order_acquire);
        }

        [[nodiscard]] std::size_t GetBufferCapacity() const noexcept
        {
            const Buffer* buffer = m_buffer.load(std::memory_order_acquire);
            return buffer != nullptr ? buffer->GetCapacity() : 0;
        }

        [[nodiscard]] bool HasBuffer() const noexcept
        {
            return m_buffer.load(std::memory_order_acquire) != nullptr;
        }

        void Push(const Record& record) noexcept
        {
            if (m_ownerBuffer == nullptr) [[unlikely]]
                createBuffer();

            if (m_ownerBuffer == nullptr || !m_ownerBuffer->TryPush(record))
                [[unlikely]]
                m_dropped.fetch_add(1, std::memory_order_relaxed);
        }

        [[nodiscard]] uint16_t GetDepth() const noexcept
        {
            return m_depth;
        }

        uint16_t EnterScope() noexcept
        {
            return m_depth++;
        }

        void LeaveScope() noexcept
        {
            --m_depth;
        }

        void Close() noexcept;

        template <std::invocable<std::span<const Record>> Function>
        std::size_t Collect(Function&& function)
        {
            const bool closed = IsClosed();

            Buffer* buffer = m_buffer.load(std::memory_order_acquire);
            if (buffer == nullptr)
                return 0;

            const std::size_t count =
                buffer->Consume(std::forward<Function>(function));
            if (closed)
                freeBuffer();
            return count;
        }

        std::size_t Discard() noexcept
        {
            const std::size_t count = Collect([](std::span<const Record>) { });
            m_dropped.fetch_add(count, std::memory_order_relaxed);
            return count;
        }

    private:
        using Buffer = Threading::SpscRingBuffer<Record>;

        void createBuffer() noexcept;
        void freeBuffer() noexcept;

        uint64_t m_threadId;
        std::atomic<std::size_t> m_capacity;
        std::atomic<bool> m_enabled { false };
        std::atomic<bool> m_closed { false };

        std::unique_ptr<Buffer> m_storage;
        std::atomic<Buffer*> m_buffer { nullptr };

        alignas(Threading::CacheLineSize) Buffer* m_ownerBuffer = nullptr;
        std::atomic<uint64_t> m_dropped { 0 };
        uint16_t m_depth = 0;
    };

    namespace Detail
    {
        inline constinit thread_local ThreadRecorder* t_recorder = nullptr;

        [[nodiscard]] ThreadRecorder& AcquireThreadRecorder() noexcept;
    } // namespace Detail

    inline ThreadRecorder& ThreadRecorder::GetCurrent() noexcept
    {
        if (Detail::t_recorder == nullptr) [[unlikely]]
            Detail::t_recorder = &Detail::AcquireThreadRecorder();
        return *Detail::t_recorder;
    }
} // namespace Utils::Benchmark
