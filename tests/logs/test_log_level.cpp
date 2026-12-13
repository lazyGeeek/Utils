#include <gtest/gtest.h>

#include <utility>

#include "utils/logs/log_level.hpp"

TEST(LogLevelTest, LogNameReturnsExpectedLabels)
{
    EXPECT_EQ(Utils::Logs::LogName(Utils::Logs::ELogLevel::Info), "INFO");
    EXPECT_EQ(Utils::Logs::LogName(Utils::Logs::ELogLevel::Debug), "DEBUG");
    EXPECT_EQ(Utils::Logs::LogName(Utils::Logs::ELogLevel::Warning), "WARNING");
    EXPECT_EQ(Utils::Logs::LogName(Utils::Logs::ELogLevel::Error), "ERROR");
}

TEST(LogLevelTest, LogColorReturnsAnsiEscapeCodes)
{
    EXPECT_EQ(Utils::Logs::LogColor(Utils::Logs::ELogLevel::Info), "\x1b[0m");
    EXPECT_EQ(Utils::Logs::LogColor(Utils::Logs::ELogLevel::Debug), "\x1b[36m");
    EXPECT_EQ(Utils::Logs::LogColor(Utils::Logs::ELogLevel::Warning),
              "\x1b[33m");
    EXPECT_EQ(Utils::Logs::LogColor(Utils::Logs::ELogLevel::Error), "\x1b[31m");
}

TEST(LogLevelTest, EnumValuesAreDistinct)
{
    EXPECT_NE(std::to_underlying(Utils::Logs::ELogLevel::Info),
              std::to_underlying(Utils::Logs::ELogLevel::Debug));
    EXPECT_NE(std::to_underlying(Utils::Logs::ELogLevel::Warning),
              std::to_underlying(Utils::Logs::ELogLevel::Error));
    EXPECT_NE(std::to_underlying(Utils::Logs::ELogLevel::Info),
              std::to_underlying(Utils::Logs::ELogLevel::Error));
}
