#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace spend {

struct DateRange {
    std::string from;
    std::string to;
};

// Decimal text such as "12.50" or "$4" becomes integer minor units.
// More than two fractional digits is rejected so the value never rounds.
[[nodiscard]] std::optional<std::int64_t> parse_amount(std::string_view text);

[[nodiscard]] std::string format_amount(std::int64_t cents);

// YYYY-MM-DD, and only if that calendar day exists.
[[nodiscard]] std::optional<std::string> parse_date(std::string_view text);

// YYYY-MM expanded to the inclusive first and last day of that month.
[[nodiscard]] std::optional<DateRange> parse_month(std::string_view text);

// Three letters, stored uppercase.
[[nodiscard]] std::optional<std::string> parse_currency(std::string_view text);

// Letters, digits, '-' and '_'. Spaces become '-'. Stored lowercase.
[[nodiscard]] std::optional<std::string> parse_category(std::string_view text);

[[nodiscard]] std::string today_local_date();

} // namespace spend
