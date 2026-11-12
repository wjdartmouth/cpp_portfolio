#include "spend/format.hpp"
#include "spend/store.hpp"

#include <gtest/gtest.h>
#include <string>

namespace {

sqlitepp::Database memory_db() {
    auto db = sqlitepp::Database::memory();
    spend::migrate(db);
    return db;
}

spend::NewExpense sample(std::int64_t cents, std::string category, std::string note,
                         std::string date, std::string currency = "USD") {
    spend::NewExpense expense;
    expense.amount_cents = cents;
    expense.category = std::move(category);
    expense.note = std::move(note);
    expense.spent_on = std::move(date);
    expense.currency = std::move(currency);
    return expense;
}

} // namespace

TEST(Store, AddListAndFilter) {
    auto db = memory_db();
    spend::Store store(db);
    const auto bus = store.add(sample(475, "transit", "bus", "2026-11-12"));
    static_cast<void>(store.add(sample(1200, "food", "lunch", "2026-11-13")));
    static_cast<void>(store.add(sample(500, "food", "coffee", "2026-10-01")));

    spend::Filter november;
    november.from = "2026-11-01";
    november.to = "2026-11-30";
    const auto rows = store.list(november);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].spent_on, "2026-11-13");
    EXPECT_EQ(rows[0].note, "lunch");
    EXPECT_EQ(rows[1].id, bus.id);
    EXPECT_EQ(rows[1].note, "bus");

    spend::Filter food = november;
    food.category = "food";
    const auto lunches = store.list(food);
    ASSERT_EQ(lunches.size(), 1u);
    EXPECT_EQ(lunches[0].note, "lunch");
}

TEST(Store, SummaryKeepsCurrenciesSeparate) {
    auto db = memory_db();
    spend::Store store(db);
    static_cast<void>(store.add(sample(1000, "food", "lunch", "2026-11-01", "USD")));
    static_cast<void>(store.add(sample(250, "food", "tip", "2026-11-02", "USD")));
    static_cast<void>(store.add(sample(500, "food", "cafe", "2026-11-03", "EUR")));

    const auto rows = store.summary(spend::Filter{});
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].currency, "EUR");
    EXPECT_EQ(rows[0].amount_cents, 500);
    EXPECT_EQ(rows[0].count, 1);
    EXPECT_EQ(rows[1].currency, "USD");
    EXPECT_EQ(rows[1].category, "food");
    EXPECT_EQ(rows[1].amount_cents, 1250);
    EXPECT_EQ(rows[1].count, 2);

    const auto text = spend::format_summary(rows, "all dates");
    EXPECT_NE(text.find("EUR\n"), std::string::npos);
    EXPECT_NE(text.find("USD\n"), std::string::npos);
    EXPECT_NE(text.find("12.50"), std::string::npos);
    EXPECT_NE(text.find("5.00"), std::string::npos);
    EXPECT_EQ(text.find("17.50"), std::string::npos);
}

TEST(Store, RemoveAndEdit) {
    auto db = memory_db();
    spend::Store store(db);
    const auto created = store.add(sample(475, "transit", "bus", "2026-11-12"));
    spend::ExpensePatch patch;
    patch.amount_cents = 500;
    patch.note = "bus fare";
    const auto updated = store.update(created.id, patch);
    ASSERT_TRUE(updated);
    EXPECT_EQ(updated->amount_cents, 500);
    EXPECT_EQ(updated->note, "bus fare");
    EXPECT_EQ(updated->category, "transit");

    EXPECT_TRUE(store.remove(created.id));
    EXPECT_FALSE(store.remove(created.id));
    EXPECT_FALSE(store.update(created.id, patch));
    EXPECT_TRUE(store.list(spend::Filter{}).empty());
}

TEST(Format, CsvEscapesCommasQuotesAndFormulas) {
    spend::Expense expense;
    expense.id = 3;
    expense.amount_cents = 475;
    expense.currency = "USD";
    expense.category = "food";
    expense.note = "=cmd(\"hi, there\")";
    expense.spent_on = "2026-11-12";
    expense.created_at = "2026-11-12T00:00:00.000000Z";
    const auto csv = spend::format_csv({expense});
    EXPECT_NE(csv.find("id,spent_on,category,amount,currency,note,created_at\n"),
              std::string::npos);
    EXPECT_NE(csv.find("4.75"), std::string::npos);
    EXPECT_NE(csv.find("\"'=cmd(\"\"hi, there\"\")\""), std::string::npos);
    EXPECT_EQ(csv.find(",=cmd"), std::string::npos);
}

TEST(Store, CategoriesAreCounted) {
    auto db = memory_db();
    spend::Store store(db);
    static_cast<void>(store.add(sample(100, "food", "a", "2026-11-01")));
    static_cast<void>(store.add(sample(100, "food", "b", "2026-11-02")));
    static_cast<void>(store.add(sample(100, "transit", "c", "2026-11-03")));
    const auto rows = store.categories();
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].category, "food");
    EXPECT_EQ(rows[0].count, 2);
    EXPECT_EQ(rows[1].category, "transit");
}
