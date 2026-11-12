#include "spend/store.hpp"

#include <chrono>
#include <format>
#include <stdexcept>
#include <utility>

namespace spend {
namespace {

constexpr std::string_view kSchema = R"sql(
CREATE TABLE expenses (
  id INTEGER PRIMARY KEY,
  amount_cents INTEGER NOT NULL CHECK (amount_cents > 0),
  currency TEXT NOT NULL CHECK (length(currency) = 3),
  category TEXT NOT NULL CHECK (length(category) > 0),
  note TEXT NOT NULL DEFAULT '',
  spent_on TEXT NOT NULL CHECK (length(spent_on) = 10),
  created_at TEXT NOT NULL
);
CREATE INDEX idx_expenses_spent_on ON expenses (spent_on, id);
CREATE INDEX idx_expenses_category ON expenses (category);
)sql";

std::string utc_now() {
    const auto now = std::chrono::system_clock::now();
    const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
    const auto micros =
        std::chrono::duration_cast<std::chrono::microseconds>(now - seconds).count();
    return std::format("{:%Y-%m-%dT%H:%M:%S}.{:06}Z", seconds, micros);
}

Expense read_expense(sqlitepp::Statement& statement) {
    Expense expense;
    expense.id = statement.column_int64(0);
    expense.amount_cents = statement.column_int64(1);
    expense.currency = statement.column_text(2);
    expense.category = statement.column_text(3);
    expense.note = statement.column_text(4);
    expense.spent_on = statement.column_text(5);
    expense.created_at = statement.column_text(6);
    return expense;
}

void bind_filter(sqlitepp::Statement& statement, const Filter& filter, int& index,
                 bool with_limit) {
    if (filter.category) {
        statement.bind(index++, *filter.category);
    }
    if (filter.from) {
        statement.bind(index++, *filter.from);
    }
    if (filter.to) {
        statement.bind(index++, *filter.to);
    }
    if (with_limit && filter.limit > 0) {
        statement.bind(index++, static_cast<std::int64_t>(filter.limit));
    }
}

std::string filter_clause(const Filter& filter, bool with_limit) {
    std::string sql;
    if (filter.category) {
        sql += " AND category = ?";
    }
    if (filter.from) {
        sql += " AND spent_on >= ?";
    }
    if (filter.to) {
        sql += " AND spent_on <= ?";
    }
    if (with_limit && filter.limit > 0) {
        sql += " LIMIT ?";
    }
    return sql;
}

} // namespace

void migrate(sqlitepp::Database& db) {
    db.migrate(1, kSchema);
}

Store::Store(sqlitepp::Database& db) : db_(db) {}

Expense Store::add(const NewExpense& expense) {
    auto statement = db_.prepare(
        "INSERT INTO expenses(amount_cents, currency, category, note, spent_on, created_at) "
        "VALUES (?, ?, ?, ?, ?, ?)");
    statement.bind(1, expense.amount_cents);
    statement.bind(2, expense.currency);
    statement.bind(3, expense.category);
    statement.bind(4, expense.note);
    statement.bind(5, expense.spent_on);
    statement.bind(6, utc_now());
    if (statement.step()) {
        throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from insert");
    }
    const auto id = db_.last_insert_rowid();
    auto stored = find(id);
    if (!stored) {
        throw sqlitepp::Error(SQLITE_ERROR, "inserted expense could not be read back");
    }
    return *stored;
}

std::optional<Expense> Store::find(std::int64_t id) const {
    auto statement =
        db_.prepare("SELECT id, amount_cents, currency, category, note, spent_on, created_at "
                    "FROM expenses WHERE id = ?");
    statement.bind(1, id);
    if (!statement.step()) {
        return std::nullopt;
    }
    return read_expense(statement);
}

std::vector<Expense> Store::list(const Filter& filter) const {
    std::string sql = "SELECT id, amount_cents, currency, category, note, spent_on, created_at "
                      "FROM expenses WHERE 1 = 1";
    sql += filter_clause(filter, false);
    sql += " ORDER BY spent_on DESC, id DESC";
    if (filter.limit > 0) {
        sql += " LIMIT ?";
    }
    auto statement = db_.prepare(sql);
    int index = 1;
    bind_filter(statement, filter, index, true);
    std::vector<Expense> rows;
    while (statement.step()) {
        rows.push_back(read_expense(statement));
    }
    return rows;
}

std::vector<SummaryRow> Store::summary(const Filter& filter) const {
    std::string sql = "SELECT currency, category, COUNT(*), SUM(amount_cents) "
                      "FROM expenses WHERE 1 = 1";
    sql += filter_clause(filter, false);
    sql += " GROUP BY currency, category "
           "ORDER BY currency ASC, SUM(amount_cents) DESC, category ASC";
    auto statement = db_.prepare(sql);
    int index = 1;
    bind_filter(statement, filter, index, false);
    std::vector<SummaryRow> rows;
    while (statement.step()) {
        SummaryRow row;
        row.currency = statement.column_text(0);
        row.category = statement.column_text(1);
        row.count = statement.column_int64(2);
        row.amount_cents = statement.column_int64(3);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<CategoryCount> Store::categories() const {
    auto statement =
        db_.prepare("SELECT category, COUNT(*) FROM expenses GROUP BY category ORDER BY category");
    std::vector<CategoryCount> rows;
    while (statement.step()) {
        rows.push_back(CategoryCount{statement.column_text(0), statement.column_int64(1)});
    }
    return rows;
}

bool Store::remove(std::int64_t id) {
    auto statement = db_.prepare("DELETE FROM expenses WHERE id = ?");
    statement.bind(1, id);
    if (statement.step()) {
        throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from delete");
    }
    return db_.changes() > 0;
}

std::optional<Expense> Store::update(std::int64_t id, const ExpensePatch& patch) {
    std::string sql = "UPDATE expenses SET ";
    bool first = true;
    auto add = [&](const char* assignment) {
        if (!first) {
            sql += ", ";
        }
        first = false;
        sql += assignment;
    };
    if (patch.amount_cents) {
        add("amount_cents = ?");
    }
    if (patch.currency) {
        add("currency = ?");
    }
    if (patch.category) {
        add("category = ?");
    }
    if (patch.note) {
        add("note = ?");
    }
    if (patch.spent_on) {
        add("spent_on = ?");
    }
    if (first) {
        return find(id);
    }
    sql += " WHERE id = ?";
    auto statement = db_.prepare(sql);
    int index = 1;
    if (patch.amount_cents) {
        statement.bind(index++, *patch.amount_cents);
    }
    if (patch.currency) {
        statement.bind(index++, *patch.currency);
    }
    if (patch.category) {
        statement.bind(index++, *patch.category);
    }
    if (patch.note) {
        statement.bind(index++, *patch.note);
    }
    if (patch.spent_on) {
        statement.bind(index++, *patch.spent_on);
    }
    statement.bind(index++, id);
    if (statement.step()) {
        throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from update");
    }
    if (db_.changes() == 0) {
        return std::nullopt;
    }
    return find(id);
}

} // namespace spend
