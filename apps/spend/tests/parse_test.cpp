#include "spend/parse.hpp"

#include <cstdint>
#include <gtest/gtest.h>

TEST(ParseAmount, AcceptsDecimalAndWholeValues) {
    EXPECT_EQ(spend::parse_amount("12.50"), 1250);
    EXPECT_EQ(spend::parse_amount("12"), 1200);
    EXPECT_EQ(spend::parse_amount("0.5"), 50);
    EXPECT_EQ(spend::parse_amount(".50"), 50);
    EXPECT_EQ(spend::parse_amount("$4"), 400);
    EXPECT_EQ(spend::parse_amount(" 8.20 "), 820);
}

TEST(ParseAmount, RejectsValuesThatWouldNeedRoundingOrAreNotPositive) {
    EXPECT_FALSE(spend::parse_amount(""));
    EXPECT_FALSE(spend::parse_amount("0"));
    EXPECT_FALSE(spend::parse_amount("0.00"));
    EXPECT_FALSE(spend::parse_amount("-1.00"));
    EXPECT_FALSE(spend::parse_amount("1.234"));
    EXPECT_FALSE(spend::parse_amount("01.00"));
    EXPECT_FALSE(spend::parse_amount("12.5.0"));
    EXPECT_FALSE(spend::parse_amount("1,250.00"));
    EXPECT_FALSE(spend::parse_amount("abc"));
}

TEST(FormatAmount, PrintsMinorUnitsAsDecimal) {
    EXPECT_EQ(spend::format_amount(1250), "12.50");
    EXPECT_EQ(spend::format_amount(5), "0.05");
    EXPECT_EQ(spend::format_amount(100), "1.00");
}

TEST(ParseDate, RequiresARealCalendarDay) {
    EXPECT_EQ(spend::parse_date("2026-11-12"), "2026-11-12");
    EXPECT_EQ(spend::parse_date("2024-02-29"), "2024-02-29");
    EXPECT_FALSE(spend::parse_date("2023-02-29"));
    EXPECT_FALSE(spend::parse_date("2026-13-01"));
    EXPECT_FALSE(spend::parse_date("2026-1-01"));
    EXPECT_FALSE(spend::parse_date("not-a-date"));
}

TEST(ParseMonth, ExpandsToInclusiveBounds) {
    const auto november = spend::parse_month("2026-11");
    ASSERT_TRUE(november);
    EXPECT_EQ(november->from, "2026-11-01");
    EXPECT_EQ(november->to, "2026-11-30");

    const auto december = spend::parse_month("2026-12");
    ASSERT_TRUE(december);
    EXPECT_EQ(december->from, "2026-12-01");
    EXPECT_EQ(december->to, "2026-12-31");

    const auto leap = spend::parse_month("2024-02");
    ASSERT_TRUE(leap);
    EXPECT_EQ(leap->to, "2024-02-29");

    const auto common = spend::parse_month("2023-02");
    ASSERT_TRUE(common);
    EXPECT_EQ(common->to, "2023-02-28");

    EXPECT_FALSE(spend::parse_month("2026-13"));
    EXPECT_FALSE(spend::parse_month("2026"));
}

TEST(ParseCurrencyAndCategory, NormalizesInput) {
    EXPECT_EQ(spend::parse_currency("usd"), "USD");
    EXPECT_FALSE(spend::parse_currency("US"));
    EXPECT_FALSE(spend::parse_currency("US1"));

    EXPECT_EQ(spend::parse_category("Food"), "food");
    EXPECT_EQ(spend::parse_category("Bus Fare"), "bus-fare");
    EXPECT_FALSE(spend::parse_category(""));
    EXPECT_FALSE(spend::parse_category("bad/category"));
    EXPECT_FALSE(spend::parse_category("-food"));
}

TEST(Today, LooksLikeADate) {
    const auto today = spend::today_local_date();
    ASSERT_TRUE(spend::parse_date(today));
    EXPECT_EQ(*spend::parse_date(today), today);
}
