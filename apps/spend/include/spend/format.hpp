#pragma once

#include "spend/store.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spend {

[[nodiscard]] std::string format_expense(const Expense& expense);
[[nodiscard]] std::string format_list(const std::vector<Expense>& rows);
[[nodiscard]] std::string format_summary(const std::vector<SummaryRow>& rows,
                                         std::string_view label);
[[nodiscard]] std::string format_categories(const std::vector<CategoryCount>& rows);
[[nodiscard]] std::string format_csv(const std::vector<Expense>& rows);
[[nodiscard]] std::string describe_range(const Filter& filter);

} // namespace spend
