#pragma once
#include "utils/non_copyable.hpp"
#include "utils/services/service_interface.hpp"
#include "utils/time/utils.hpp"

#include <mutex>

namespace Utils::Time
{
    // All functions can be called from several threads at once. Call UpdateDelta
    // from one place per frame, because every call starts a new delta.
    class GlobalClock : public NonCopyable, public Services::IService
    {
    public:
        GlobalClock();
        ~GlobalClock() override = default;

        void Start();
        void UpdateDelta();

        double GetDeltaMillisec();
        double GetDurationMillisec();

    private:
        std::mutex m_mutex;
        SteadyClock::time_point m_start;
        SteadyClock::time_point m_lastDeltaPoint;

        Duration m_delta { 0.0 };
    };
} // namespace Utils::Time

