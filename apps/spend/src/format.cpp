#include "spend/format.hpp"

#include "spend/parse.hpp"

#include <format>

namespace spend {
namespace {

std::string clip(std::string_view text, std::size_t width) {
    if (text.size() <= width) {
        return std::string(text);
    }
    if (width <= 3) {
        return std::string(text.substr(0, width));
    }
    return std::string(text.substr(0, width - 3)) + "...";
}

// Spreadsheet apps treat a leading =, +, -, or @ as a formula. Prefix a quote
// so an exported note cannot become an executable cell.
std::string csv_field(std::string_view value) {
    std::string text(value);
    if (!text.empty()) {
        const char front = text.front();
        if (front == '=' || front == '+' || front == '-' || front == '@') {
            text.insert(text.begin(), '\'');
        }
    }
    const bool quote = text.find_first_of(",\"\r\n") != std::string::npos;
    if (!quote) {
        return text;
    }
    std::string out = "\"";
    for (char c : text) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

} // namespace

std::string format_expense(const Expense& expense) {
    return std::format("{}  {}  {} {}  {}  {}\n", expense.id, expense.spent_on,
                       format_amount(expense.amount_cents), expense.currency, expense.category,
                       expense.note);
}

std::string format_list(const std::vector<Expense>& rows) {
    if (rows.empty()) {
        return "no expenses\n";
    }
    std::string out = "id     date         category          amount  currency  note\n";
    for (const auto& row : rows) {
        out += std::format("{:<6} {:<12} {:<16} {:>8}  {:<8}  {}\n", row.id, row.spent_on,
                           clip(row.category, 16), format_amount(row.amount_cents), row.currency,
                           row.note);
    }
    return out;
}

std::string format_summary(const std::vector<SummaryRow>& rows, std::string_view label) {
    std::string out = std::string(label) + "\n";
    if (rows.empty()) {
        out += "no expenses\n";
        return out;
    }
    std::string currency;
    std::int64_t total_count = 0;
    std::int64_t total_cents = 0;
    auto flush = [&] {
        if (currency.empty()) {
            return;
        }
        out += std::format("  {:<16} {:>5}  {:>10}\n", "total", total_count,
                           format_amount(total_cents));
    };
    for (const auto& row : rows) {
        if (row.currency != currency) {
            flush();
            currency = row.currency;
            total_count = 0;
            total_cents = 0;
            out += currency;
            out.push_back('\n');
        }
        out += std::format("  {:<16} {:>5}  {:>10}\n", row.category, row.count,
                           format_amount(row.amount_cents));
        total_count += row.count;
        total_cents += row.amount_cents;
    }
    flush();
    return out;
}

std::string format_categories(const std::vector<CategoryCount>& rows) {
    if (rows.empty()) {
        return "no categories\n";
    }
    std::string out;
    for (const auto& row : rows) {
        out += std::format("{}  {}\n", row.category, row.count);
    }
    return out;
}

std::string format_csv(const std::vector<Expense>& rows) {
    std::string out = "id,spent_on,category,amount,currency,note,created_at\n";
    for (const auto& row : rows) {
        out += std::format("{},{},{},{},{},{},{}\n", row.id, csv_field(row.spent_on),
                           csv_field(row.category), format_amount(row.amount_cents),
                           csv_field(row.currency), csv_field(row.note), csv_field(row.created_at));
    }
    return out;
}

std::string describe_range(const Filter& filter) {
    if (filter.from && filter.to) {
        return *filter.from + " to " + *filter.to;
    }
    if (filter.from) {
        return "from " + *filter.from;
    }
    if (filter.to) {
        return "through " + *filter.to;
    }
    return "all dates";
}

} // namespace spend
