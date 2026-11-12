#pragma once

#include "sqlitepp/database.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace spend {

struct Expense {
    std::int64_t id = 0;
    std::int64_t amount_cents = 0;
    std::string currency;
    std::string category;
    std::string note;
    std::string spent_on;
    std::string created_at;
};

struct NewExpense {
    std::int64_t amount_cents = 0;
    std::string currency;
    std::string category;
    std::string note;
    std::string spent_on;
};

struct ExpensePatch {
    std::optional<std::int64_t> amount_cents;
    std::optional<std::string> currency;
    std::optional<std::string> category;
    std::optional<std::string> note;
    std::optional<std::string> spent_on;
};

struct Filter {
    std::optional<std::string> category;
    std::optional<std::string> from;
    std::optional<std::string> to;
    // Zero means no LIMIT. List uses a small cap; export uses a larger one.
    int limit = 0;
};

struct SummaryRow {
    std::string currency;
    std::string category;
    std::int64_t count = 0;
    std::int64_t amount_cents = 0;
};

struct CategoryCount {
    std::string category;
    std::int64_t count = 0;
};

void migrate(sqlitepp::Database& db);

class Store {
public:
    explicit Store(sqlitepp::Database& db);

    [[nodiscard]] Expense add(const NewExpense& expense);
    [[nodiscard]] std::vector<Expense> list(const Filter& filter) const;
    [[nodiscard]] std::vector<SummaryRow> summary(const Filter& filter) const;
    [[nodiscard]] std::vector<CategoryCount> categories() const;
    [[nodiscard]] bool remove(std::int64_t id);
    [[nodiscard]] std::optional<Expense> update(std::int64_t id, const ExpensePatch& patch);

private:
    sqlitepp::Database& db_;

    [[nodiscard]] std::optional<Expense> find(std::int64_t id) const;
};

} // namespace spend
