#include "utils/benchmark/thread_recorder.hpp"
#include "utils/benchmark/recorder_registry.hpp"
#include "utils/threading/thread_id.hpp"
#include "utils/threading/thread_name.hpp"

#include <exception>

namespace Utils::Benchmark
{
    void ThreadRecorder::Close() noexcept
    {
        m_enabled.store(false, std::memory_order_relaxed);
        m_ownerBuffer = nullptr;
        m_closed.store(true, std::memory_order_release);
    }

    void ThreadRecorder::createBuffer() noexcept
    {
        if (m_closed.load(std::memory_order_relaxed))
            return;

        try {
            m_storage = std::make_unique<Buffer>(
                m_capacity.load(std::memory_order_relaxed));
        } catch (const std::exception&) {
            // No memory, or an impossible capacity. The caller counts the
            // record as dropped.
            return;
        }
        m_ownerBuffer = m_storage.get();
        m_buffer.store(m_ownerBuffer, std::memory_order_release);
    }

    void ThreadRecorder::freeBuffer() noexcept
    {
        m_buffer.store(nullptr, std::memory_order_relaxed);
        m_storage.reset();
    }

    namespace
    {
        constinit thread_local bool t_exited = false;

        struct ThreadExitGuard
        {
            ThreadRecorder* Recorder = nullptr;

            ThreadExitGuard() = default;
            ~ThreadExitGuard()
            {
                if (Recorder != nullptr)
                    RecorderRegistry::Get().Close(*Recorder);
                t_exited = true;
            }

            ThreadExitGuard(const ThreadExitGuard&) = delete;
            ThreadExitGuard(ThreadExitGuard&&) = delete;
            ThreadExitGuard& operator=(const ThreadExitGuard&) = delete;
            ThreadExitGuard& operator=(ThreadExitGuard&&) = delete;
        };
    } // namespace

    ThreadRecorder& Detail::AcquireThreadRecorder() noexcept
    {
        if (t_exited)
            return RecorderRegistry::Get().GetClosedRecorder();

        thread_local ThreadExitGuard guard;
        if (guard.Recorder == nullptr)
            guard.Recorder = &RecorderRegistry::Get().Create(
                Threading::GetCurrentThreadId(),
                Threading::GetCurrentThreadName());
        return *guard.Recorder;
    }
} // namespace Utils::Benchmark
