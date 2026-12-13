#include "utils/time/global_clock.hpp"

namespace Utils::Time
{
    namespace
    {
        // Keeps the fraction: frames are often only a few milliseconds long.
        using FractionalMillisecs = std::chrono::duration<double, std::milli>;
    } // namespace

    GlobalClock::GlobalClock()
        : m_start { SteadyClock::now() },
          m_lastDeltaPoint { SteadyClock::now() }
    { }

    void GlobalClock::Start()
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        m_start = SteadyClock::now();
        m_lastDeltaPoint = m_start;
        m_delta = Duration { 0.0 };
    }

    void GlobalClock::UpdateDelta()
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        SteadyClock::time_point now = SteadyClock::now();
        m_delta = now - m_lastDeltaPoint;
        m_lastDeltaPoint = now;
    }

    double GlobalClock::GetDeltaMillisec()
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        return FractionalMillisecs(m_delta).count();
    }

    double GlobalClock::GetDurationMillisec()
    {
        const std::scoped_lock<std::mutex> lock(m_mutex);
        return FractionalMillisecs(SteadyClock::now() - m_start).count();
    }
} // namespace Utils::Time

