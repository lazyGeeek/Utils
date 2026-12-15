#include "utils/threading/thread_name.hpp"
#include <gtest/gtest.h>

#include <string>
#include <thread>

namespace Utils::Threading
{
    TEST(ThreadNameTest, ReturnsTheNameThatWasSet)
    {
        std::string name;
        std::thread([&] {
            EXPECT_TRUE(SetCurrentThreadName("Worker"));
            name = GetCurrentThreadName();
        }).join();

        EXPECT_EQ(name, "Worker");
    }

    TEST(ThreadNameTest, ShortensLongNamesWhereNeeded)
    {
        const std::string longName = "AVeryLongNameForAThread";
        std::string name;
        std::thread([&] {
            EXPECT_TRUE(SetCurrentThreadName(longName));
            name = GetCurrentThreadName();
        }).join();

        EXPECT_FALSE(name.empty());
        EXPECT_TRUE(name.size() > 10);
        EXPECT_TRUE(longName.starts_with(name));
    }

    TEST(ThreadNameTest, DoesNotCutACharacterInHalf)
    {
        // 14 ASCII bytes and a 2-byte character, which doesn't fit into 15
        // bytes on Linux.
        const std::string longName = "ABCDEFGHIJKLMN\xC3\xA4";
        std::string name;
        std::thread([&] {
            EXPECT_TRUE(SetCurrentThreadName(longName));
            name = GetCurrentThreadName();
        }).join();

        EXPECT_TRUE(name == longName || name == "ABCDEFGHIJKLMN") << name;
    }
} // namespace Utils::Threading
