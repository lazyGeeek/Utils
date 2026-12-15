#include <gtest/gtest.h>

#include <cstdint>
#include <set>

#include "utils/random.hpp"

namespace Utils
{
    TEST(RandomTest, GetIntReturnsValueWithinInclusiveRange)
    {
        for (int i = 0; i < 100; ++i) {
            const int value = GetRandom(-10, 10);
            EXPECT_GE(value, -10);
            EXPECT_LE(value, 10);
        }
    }

    TEST(RandomTest, GetIntReturnsExactValueWhenMinEqualsMax)
    {
        for (int i = 0; i < 20; ++i)
            EXPECT_EQ(GetRandom(7, 7), 7);
    }

    TEST(RandomTest, GetIntProducesMultipleDistinctValuesAcrossRange)
    {
        std::set<int> values;
        for (int i = 0; i < 200; ++i)
            values.insert(GetRandom(0, 100));

        EXPECT_GT(values.size(), 1U);
    }

    TEST(RandomTest, GetFloatReturnsValueWithinInclusiveRange)
    {
        for (int i = 0; i < 100; ++i) {
            const float value = GetRandom(-1.0f, 1.0f);
            EXPECT_GE(value, -1.0f);
            EXPECT_LE(value, 1.0f);
        }
    }

    TEST(RandomTest, GetFloatReturnsExactValueWhenMinEqualsMax)
    {
        for (int i = 0; i < 20; ++i)
            EXPECT_FLOAT_EQ(GetRandom(3.5f, 3.5f), 3.5f);
    }

    TEST(RandomTest, GetFloatProducesMultipleDistinctValuesAcrossRange)
    {
        std::set<float> values;
        for (int i = 0; i < 200; ++i)
            values.insert(GetRandom(0.0f, 1.0f));

        EXPECT_GT(values.size(), 1U);
    }

    TEST(RandomTest, SupportsEightBitIntegers)
    {
        for (int i = 0; i < 100; ++i) {
            const auto value = GetRandom<std::int8_t>(-5, 5);
            EXPECT_GE(value, -5);
            EXPECT_LE(value, 5);
        }
    }

    TEST(RandomTest, GetSupportsCharacterTypesAndBool)
    {
        for (int i = 0; i < 50; ++i) {
            const auto c16 = GetRandom<char16_t>(u'a', u'z');
            EXPECT_GE(c16, u'a');
            EXPECT_LE(c16, u'z');

            const auto wide = GetRandom<wchar_t>(L'a', L'z');
            EXPECT_GE(wide, L'a');
            EXPECT_LE(wide, L'z');

            const auto narrow = GetRandom<char>('a', 'z');
            EXPECT_GE(narrow, 'a');
            EXPECT_LE(narrow, 'z');

            EXPECT_TRUE(GetRandom<bool>(true, true));
        }
    }

    TEST(RandomTest, GetKeepsTheFullRangeOf64BitTypes)
    {
        constexpr auto Min = INT64_MIN;
        constexpr auto Max = INT64_MIN + 1;
        for (int i = 0; i < 20; ++i) {
            const auto value = GetRandom<int64_t>(Min, Max);
            EXPECT_GE(value, Min);
            EXPECT_LE(value, Max);
        }
    }
} // namespace Utils

