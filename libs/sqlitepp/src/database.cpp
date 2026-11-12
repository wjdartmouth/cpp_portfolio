#include "sqlitepp/database.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace sqlitepp {
namespace {

[[noreturn]] void fail(sqlite3* db, int rc, std::string_view context) {
    const char* detail = db != nullptr ? sqlite3_errmsg(db) : "sqlite error";
    const int code = db != nullptr ? sqlite3_extended_errcode(db) : rc;
    throw Error(code, std::string(context) + ": " + detail);
}

} // namespace

Error::Error(int code, std::string message) : std::runtime_error(std::move(message)), code_(code) {}

Statement::Statement(sqlite3* db, std::string_view sql) : db_(db) {
    if (db_ == nullptr) {
        throw Error(SQLITE_MISUSE, "prepare on a closed database");
    }
    if (sql.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw Error(SQLITE_TOOBIG, "SQL text is too large");
    }
    const int rc =
        sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt_, nullptr);
    if (rc != SQLITE_OK) {
        fail(db_, rc, "prepare");
    }
}

Statement::Statement(Statement&& other) noexcept
    : db_(std::exchange(other.db_, nullptr)), stmt_(std::exchange(other.stmt_, nullptr)) {}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
        db_ = std::exchange(other.db_, nullptr);
        stmt_ = std::exchange(other.stmt_, nullptr);
    }
    return *this;
}

Statement::~Statement() {
    if (stmt_ != nullptr) {
        sqlite3_finalize(stmt_);
    }
}

void Statement::check(int rc, std::string_view context) const {
    if (rc != SQLITE_OK) {
        fail(db_, rc, context);
    }
}

void Statement::bind(int index, std::int64_t value) {
    check(sqlite3_bind_int64(stmt_, index, value), "bind integer");
}

void Statement::bind(int index, std::string_view value) {
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw Error(SQLITE_TOOBIG, "text value is too large");
    }
    // SQLITE_TRANSIENT is a C cast inside the SQLite header. Keep the diagnostic
    // local so the rest of the file still builds with -Wold-style-cast.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#endif
    const int rc = sqlite3_bind_text(stmt_, index, value.data(), static_cast<int>(value.size()),
                                     SQLITE_TRANSIENT);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    check(rc, "bind text");
}

void Statement::bind(int index, std::nullptr_t) {
    check(sqlite3_bind_null(stmt_, index), "bind null");
}

bool Statement::step() {
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) {
        return true;
    }
    if (rc == SQLITE_DONE) {
        return false;
    }
    fail(db_, rc, "step");
}

void Statement::reset() {
    const int rc = sqlite3_reset(stmt_);
    if (rc != SQLITE_OK) {
        fail(db_, rc, "reset");
    }
    check(sqlite3_clear_bindings(stmt_), "clear bindings");
}

int Statement::column_count() const {
    return sqlite3_column_count(stmt_);
}

void Statement::check_column(int index) const {
    if (index < 0 || index >= column_count()) {
        throw Error(SQLITE_RANGE, "column index out of range");
    }
}

bool Statement::column_is_null(int index) const {
    check_column(index);
    return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
}

std::int64_t Statement::column_int64(int index) const {
    check_column(index);
    return sqlite3_column_int64(stmt_, index);
}

std::string Statement::column_text(int index) const {
    check_column(index);
    if (sqlite3_column_type(stmt_, index) == SQLITE_NULL) {
        return {};
    }
    const auto* text = sqlite3_column_text(stmt_, index);
    const int bytes = sqlite3_column_bytes(stmt_, index);
    if (text == nullptr || bytes <= 0) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(bytes));
}

Database::Database(sqlite3* db, bool enable_wal) : db_(db) {
    execute("PRAGMA foreign_keys = ON");
    execute("PRAGMA busy_timeout = 5000");
    if (enable_wal) {
        execute("PRAGMA journal_mode = WAL");
    }
}

Database Database::open(const std::filesystem::path& path) {
    sqlite3* raw = nullptr;
    const auto bytes = path.string();
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    const int rc = sqlite3_open_v2(bytes.c_str(), &raw, flags, nullptr);
    if (rc != SQLITE_OK) {
        std::string message = raw != nullptr ? sqlite3_errmsg(raw) : "sqlite open failed";
        if (raw != nullptr) {
            sqlite3_close(raw);
        }
        throw Error(rc, "open " + path.string() + ": " + message);
    }
    return Database(raw, true);
}

Database Database::memory() {
    sqlite3* raw = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    const int rc = sqlite3_open_v2(":memory:", &raw, flags, nullptr);
    if (rc != SQLITE_OK) {
        std::string message = raw != nullptr ? sqlite3_errmsg(raw) : "sqlite open failed";
        if (raw != nullptr) {
            sqlite3_close(raw);
        }
        throw Error(rc, std::string("open :memory:: ") + message);
    }
    return Database(raw, false);
}

Database::Database(Database&& other) noexcept : db_(std::exchange(other.db_, nullptr)) {}

Database& Database::operator=(Database&& other) noexcept {
    if (this != &other) {
        close();
        db_ = std::exchange(other.db_, nullptr);
    }
    return *this;
}

Database::~Database() {
    close();
}

void Database::close() noexcept {
    if (db_ != nullptr) {
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
}

sqlite3* Database::handle() const {
    if (db_ == nullptr) {
        throw Error(SQLITE_MISUSE, "database is closed");
    }
    return db_;
}

void Database::execute(std::string_view sql) {
    sqlite3* db = handle();
    char* message = nullptr;
    const std::string text(sql);
    const int rc = sqlite3_exec(db, text.c_str(), nullptr, nullptr, &message);
    if (rc != SQLITE_OK) {
        std::string detail = message != nullptr ? message : sqlite3_errmsg(db);
        sqlite3_free(message);
        throw Error(sqlite3_extended_errcode(db), detail);
    }
}

Statement Database::prepare(std::string_view sql) {
    return Statement(handle(), sql);
}

void Database::migrate(int version, std::string_view sql) {
    if (version < 1) {
        throw Error(SQLITE_MISUSE, "migration version must be positive");
    }
    execute("CREATE TABLE IF NOT EXISTS schema_migrations ("
            "version INTEGER PRIMARY KEY,"
            "applied_at TEXT NOT NULL)");

    Transaction transaction(*this);
    std::int64_t current = 0;
    {
        Statement query = prepare("SELECT COALESCE(MAX(version), 0) FROM schema_migrations");
        if (!query.step()) {
            throw Error(SQLITE_ERROR, "schema version query returned no row");
        }
        current = query.column_int64(0);
    }
    if (current >= version) {
        transaction.commit();
        return;
    }
    if (current + 1 != version) {
        throw Error(SQLITE_ERROR, "cannot apply migration " + std::to_string(version) +
                                      " over version " + std::to_string(current));
    }
    execute(sql);
    {
        Statement insert = prepare(
            "INSERT INTO schema_migrations(version, applied_at) VALUES (?, datetime('now'))");
        insert.bind(1, static_cast<std::int64_t>(version));
        if (insert.step()) {
            throw Error(SQLITE_ERROR, "unexpected row from migration insert");
        }
    }
    transaction.commit();
}

std::int64_t Database::last_insert_rowid() const {
    return sqlite3_last_insert_rowid(handle());
}

int Database::changes() const {
    return sqlite3_changes(handle());
}

Transaction::Transaction(Database& db) : db_(&db) {
    db_->execute("BEGIN IMMEDIATE");
}

Transaction::~Transaction() {
    if (!open_ || db_ == nullptr) {
        return;
    }
    try {
        db_->execute("ROLLBACK");
    } catch (const Error&) {
        // Destructors do not throw. A failed rollback leaves the connection for
        // the caller to notice on the next statement.
    }
}

void Transaction::commit() {
    if (!open_ || db_ == nullptr) {
        return;
    }
    db_->execute("COMMIT");
    open_ = false;
}

} // namespace sqlitepp
