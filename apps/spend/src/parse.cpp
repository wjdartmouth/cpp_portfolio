#include "spend/parse.hpp"

#include <cctype>
#include <charconv>
#include <chrono>
#include <exception>
#include <format>
#include <system_error>

namespace spend {
namespace {

[[nodiscard]] bool all_digits(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    for (unsigned char c : text) {
        if (std::isdigit(c) == 0) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

[[nodiscard]] bool parse_int(std::string_view text, int& value) {
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

} // namespace

std::optional<std::int64_t> parse_amount(std::string_view text) {
    text = trim(text);
    if (text.empty()) {
        return std::nullopt;
    }
    if (text.front() == '$') {
        text.remove_prefix(1);
    }
    if (text.empty() || text.front() == '+' || text.front() == '-') {
        return std::nullopt;
    }

    std::string_view whole = text;
    std::string_view fraction;
    if (const auto dot = text.find('.'); dot != std::string_view::npos) {
        if (text.find('.', dot + 1) != std::string_view::npos) {
            return std::nullopt;
        }
        whole = text.substr(0, dot);
        fraction = text.substr(dot + 1);
        if (fraction.size() > 2) {
            return std::nullopt;
        }
    }
    if (whole.empty()) {
        whole = "0";
    }
    if (!all_digits(whole) || (!fraction.empty() && !all_digits(fraction))) {
        return std::nullopt;
    }
    if (whole.size() > 1 && whole.front() == '0') {
        return std::nullopt;
    }
    if (whole.size() > 10) {
        return std::nullopt;
    }

    std::int64_t dollars = 0;
    const auto whole_result = std::from_chars(whole.data(), whole.data() + whole.size(), dollars);
    if (whole_result.ec != std::errc{} || whole_result.ptr != whole.data() + whole.size()) {
        return std::nullopt;
    }

    std::string padded(fraction);
    if (padded.size() == 1) {
        padded.push_back('0');
    }
    if (padded.empty()) {
        padded = "00";
    }
    int cents = 0;
    if (!parse_int(padded, cents)) {
        return std::nullopt;
    }

    constexpr std::int64_t kMaxDollars = 1'000'000'000;
    if (dollars > kMaxDollars || (dollars == kMaxDollars && cents > 0)) {
        return std::nullopt;
    }
    const std::int64_t minor = dollars * 100 + cents;
    if (minor <= 0) {
        return std::nullopt;
    }
    return minor;
}

std::string format_amount(std::int64_t cents) {
    const char* sign = cents < 0 ? "-" : "";
    const std::int64_t absolute = cents < 0 ? -cents : cents;
    return std::format("{}{}.{:02}", sign, absolute / 100, absolute % 100);
}

std::optional<std::string> parse_date(std::string_view text) {
    text = trim(text);
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return std::nullopt;
    }
    int year = 0;
    int month = 0;
    int day = 0;
    if (!parse_int(text.substr(0, 4), year) || !parse_int(text.substr(5, 2), month) ||
        !parse_int(text.substr(8, 2), day)) {
        return std::nullopt;
    }
    if (year < 1970 || year > 9999) {
        return std::nullopt;
    }
    const std::chrono::year_month_day ymd{std::chrono::year{year},
                                          std::chrono::month{static_cast<unsigned>(month)},
                                          std::chrono::day{static_cast<unsigned>(day)}};
    if (!ymd.ok()) {
        return std::nullopt;
    }
    return std::format("{:04}-{:02}-{:02}", year, month, day);
}

std::optional<DateRange> parse_month(std::string_view text) {
    text = trim(text);
    if (text.size() != 7 || text[4] != '-') {
        return std::nullopt;
    }
    int year = 0;
    int month = 0;
    if (!parse_int(text.substr(0, 4), year) || !parse_int(text.substr(5, 2), month)) {
        return std::nullopt;
    }
    if (year < 1970 || year > 9999 || month < 1 || month > 12) {
        return std::nullopt;
    }
    const auto last = std::chrono::year{year} / std::chrono::month{static_cast<unsigned>(month)} /
                      std::chrono::last;
    DateRange range;
    range.from = std::format("{:04}-{:02}-01", year, month);
    range.to = std::format("{:04}-{:02}-{:02}", year, month, static_cast<unsigned>(last.day()));
    return range;
}

std::optional<std::string> parse_currency(std::string_view text) {
    text = trim(text);
    if (text.size() != 3) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(3);
    for (unsigned char c : text) {
        if (std::isalpha(c) == 0) {
            return std::nullopt;
        }
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

std::optional<std::string> parse_category(std::string_view text) {
    text = trim(text);
    if (text.empty() || text.size() > 32) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if (std::isalnum(c) != 0) {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        } else if (std::isspace(c) != 0) {
            out.push_back('-');
        } else {
            return std::nullopt;
        }
    }
    if (out.empty() || out.front() == '-' || out.back() == '-') {
        return std::nullopt;
    }
    return out;
}

std::string today_local_date() {
    const auto now = std::chrono::system_clock::now();
    try {
        const std::chrono::zoned_time zoned{std::chrono::current_zone(), now};
        const std::chrono::year_month_day ymd{
            std::chrono::floor<std::chrono::days>(zoned.get_local_time())};
        return std::format("{:04}-{:02}-{:02}", static_cast<int>(ymd.year()),
                           static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()));
    } catch (const std::exception&) {
        const std::chrono::year_month_day ymd{std::chrono::floor<std::chrono::days>(now)};
        return std::format("{:04}-{:02}-{:02}", static_cast<int>(ymd.year()),
                           static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()));
    }
}

} // namespace spend
