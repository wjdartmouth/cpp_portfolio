#pragma once

#include <cstdint>
#include <filesystem>
#include <sqlite3.h>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sqlitepp {

// One error from SQLite or from misuse of this wrapper. SQL failures throw.
// Callers that want a domain-level result (not found, invalid input) should
// catch this at the boundary and translate it.
class Error : public std::runtime_error {
public:
    Error(int code, std::string message);

    [[nodiscard]] int code() const noexcept { return code_; }

private:
    int code_;
};

// Prepared statement. Must not outlive the Database that created it.
// Parameter indexes are 1-based. Column indexes are 0-based.
class Statement {
public:
    Statement(sqlite3* db, std::string_view sql);
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    Statement(Statement&& other) noexcept;
    Statement& operator=(Statement&& other) noexcept;
    ~Statement();

    void bind(int index, std::int64_t value);
    void bind(int index, std::string_view value);
    void bind(int index, std::nullptr_t);

    // Returns true when a row is available, false when the statement is done.
    [[nodiscard]] bool step();
    void reset();

    [[nodiscard]] int column_count() const;
    [[nodiscard]] bool column_is_null(int index) const;
    [[nodiscard]] std::int64_t column_int64(int index) const;
    [[nodiscard]] std::string column_text(int index) const;

private:
    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;

    void check(int rc, std::string_view context) const;
    void check_column(int index) const;
};

// One SQLite connection.
//
// Move-only. Not thread-safe: a caller that shares a Database across threads
// has to serialize use. Connections are opened with SQLITE_OPEN_FULLMUTEX as
// well, which is a backstop, not a substitute for a clear locking policy.
// execute() is for trusted SQL. Values that come from outside the program go
// through Statement::bind.
class Database {
public:
    [[nodiscard]] static Database open(const std::filesystem::path& path);
    [[nodiscard]] static Database memory();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&& other) noexcept;
    Database& operator=(Database&& other) noexcept;
    ~Database();

    void execute(std::string_view sql);
    [[nodiscard]] Statement prepare(std::string_view sql);

    // Applies `sql` when the current schema version is exactly `version - 1`.
    // Re-applying the same version is a no-op. Versions must be applied in order.
    void migrate(int version, std::string_view sql);

    [[nodiscard]] std::int64_t last_insert_rowid() const;
    [[nodiscard]] int changes() const;

private:
    explicit Database(sqlite3* db, bool enable_wal);

    sqlite3* db_ = nullptr;

    void close() noexcept;
    [[nodiscard]] sqlite3* handle() const;
};

// Rolls back unless commit() succeeds. Not movable and not nestable.
class Transaction {
public:
    explicit Transaction(Database& db);
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction();

    void commit();

private:
    Database* db_ = nullptr;
    bool open_ = true;
};

} // namespace sqlitepp
