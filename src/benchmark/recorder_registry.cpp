#include "utils/benchmark/recorder_registry.hpp"

#include <memory>
#include <utility>

namespace Utils::Benchmark
{
    RecorderRegistry::RecorderRegistry()
    {
        m_closedRecorder.Close();
    }

    RecorderRegistry& RecorderRegistry::Get()
    {
        static auto& registry = *new RecorderRegistry();
        return registry;
    }

    ThreadRecorder& RecorderRegistry::Create(uint64_t threadId,
                                             std::string name)
    {
        auto recorder = std::make_unique<ThreadRecorder>(
            ThreadRecorder::Settings { .ThreadId = threadId });

        const std::scoped_lock<std::mutex> lock(m_mutex);

        recorder->SetEnabled(m_enabled);
        recorder->SetCapacity(m_capacity);
        m_names[recorder.get()] = std::move(name);
        m_recorders.push_back(recorder.get());

        return *recorder.release();
    }

    void RecorderRegistry::Close(ThreadRecorder& recorder) noexcept
    {
        bool keep = false;
        {
            const std::scoped_lock<std::mutex> lock(m_mutex);
            recorder.Close();
            keep = m_enabled || m_collecting;
        }

        if (!keep) {
            const std::scoped_lock<std::mutex> lock(m_collectMutex);
            recorder.Discard();
        }
    }

    ThreadRecorder& RecorderRegistry::GetClosedRecorder() noexcept
    {
        return m_closedRecorder;
    }

    void RecorderRegistry::SetEnabled(bool enabled) noexcept
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        m_enabled = enabled;

        for (auto* recorder : m_recorders) {
            if (!recorder->IsClosed())
                recorder->SetEnabled(enabled);
        }
    }

    void RecorderRegistry::SetCollecting(bool collecting) noexcept
    {
        {
            const std::scoped_lock<std::mutex> lock(m_mutex);
            m_collecting = collecting;
            if (collecting || m_enabled)
                return;
        }

        const std::scoped_lock lock(m_collectMutex, m_mutex);
        for (auto* recorder : m_recorders) {
            if (recorder->IsClosed())
                recorder->Discard();
        }
    }

    void RecorderRegistry::SetCapacity(std::size_t capacity) noexcept
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        m_capacity = capacity;

        for (auto* recorder : m_recorders)
            recorder->SetCapacity(capacity);
    }

    void RecorderRegistry::SetThreadName(const ThreadRecorder& recorder,
                                         std::string name)
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        m_names[&recorder] = std::move(name);
    }

    std::string RecorderRegistry::GetThreadName(const ThreadRecorder& recorder)
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        const auto it = m_names.find(&recorder);
        return it != m_names.end() ? it->second : std::string {};
    }

    void RecorderRegistry::ForEach(
        const std::function<void(ThreadRecorder&)>& function)
    {
        std::vector<ThreadRecorder*> recorders;
        {
            const std::scoped_lock<std::mutex> lock(m_mutex);
            recorders = m_recorders;
        }

        const std::scoped_lock<std::mutex> lock(m_collectMutex);
        for (auto* recorder : recorders)
            function(*recorder);
    }
} // namespace Utils::Benchmark
