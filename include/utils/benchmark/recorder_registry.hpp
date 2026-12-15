#pragma once

#include "utils/benchmark/thread_recorder.hpp"
#include "utils/non_copyable.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Utils::Benchmark
{
    class RecorderRegistry : public NonCopyable
    {
    public:
        static RecorderRegistry& Get();

        ThreadRecorder& Create(uint64_t threadId, std::string name);
        void Close(ThreadRecorder& recorder) noexcept;

        ThreadRecorder& GetClosedRecorder() noexcept;

        void SetEnabled(bool enabled) noexcept;

        void SetCollecting(bool collecting) noexcept;
        void SetCapacity(std::size_t capacity) noexcept;

        void SetThreadName(const ThreadRecorder& recorder, std::string name);
        [[nodiscard]] std::string GetThreadName(const ThreadRecorder& recorder);

        void ForEach(const std::function<void(ThreadRecorder&)>& function);

    private:
        RecorderRegistry();
        ~RecorderRegistry() = default;

        std::mutex m_mutex;
        std::mutex m_collectMutex;

        std::vector<ThreadRecorder*> m_recorders;
        std::unordered_map<const ThreadRecorder*, std::string> m_names;
        ThreadRecorder m_closedRecorder { ThreadRecorder::Settings {} };
        std::size_t m_capacity = ThreadRecorder::Settings {}.Capacity;
        bool m_enabled = false;
        bool m_collecting = false;
    };
} // namespace Utils::Benchmark
