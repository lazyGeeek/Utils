#include "utils/logs/logger.hpp"
#include "utils/time/date.hpp"

#include <iostream>

namespace Utils::Logs
{
    void Logger::EnableConsole(bool console) noexcept
    {
        std::scoped_lock<std::recursive_mutex> lock(m_mutex);
        m_console = console;
    }

    bool Logger::SetFile(std::filesystem::path path, bool append)
    {
        std::scoped_lock<std::recursive_mutex> lock(m_mutex);
        // std::ofstream adds std::ios::out itself.
        std::ofstream tmp(path, append ? std::ios::app : std::ios::trunc);
        if (!tmp)
            return false;

        m_fileStream.swap(tmp);
        m_filePath = std::move(path);

        return true;
    }

    void Logger::SetCallback(std::function<void(std::string_view)> callback)
    {
        std::scoped_lock<std::recursive_mutex> lock(m_mutex);
        m_callback = std::move(callback);
    }

    void Logger::SetMinLogLevel(ELogLevel minLevel) noexcept
    {
        m_minLevel.store(minLevel, std::memory_order_relaxed);
    }

    void Logger::writeRecord(ELogLevel level, std::string&& message)
    {
        std::scoped_lock<std::recursive_mutex> lock(m_mutex);

        const auto timestamp = Time::GetDateAndTime();
        const auto lvl = LogName(level);
        const auto color = LogColor(level);

        auto line = std::format("[{}] [{}] {}", timestamp, lvl, message);

        // Acquire sink mutex and then write to sinks.
        // Call a copy, because the callback may replace itself.
        if (const auto callback = m_callback)
            callback(line);

        if (m_console) {
            auto consoleLine =
                std::format("{}{}{}\n", color, line, LogColor(ELogLevel::Info));
            std::cout << consoleLine;
        }

        if (m_fileStream.is_open()) {
            m_fileStream << line << '\n';
            m_fileStream.flush();
        }
    }

} // namespace Utils::Logs
