#include "sqlitepp/database.hpp"

#include <gtest/gtest.h>
#include <stdexcept>
#include <string>

namespace {

sqlitepp::Database open_memory() {
    return sqlitepp::Database::memory();
}

} // namespace

TEST(Database, RoundTrip) {
    auto db = open_memory();
    db.execute("CREATE TABLE notes (id INTEGER PRIMARY KEY, body TEXT)");
    {
        auto insert = db.prepare("INSERT INTO notes(body) VALUES (?)");
        insert.bind(1, std::string_view{"hello"});
        EXPECT_FALSE(insert.step());
    }
    const auto id = db.last_insert_rowid();
    auto query = db.prepare("SELECT id, body FROM notes WHERE id = ?");
    query.bind(1, id);
    ASSERT_TRUE(query.step());
    EXPECT_EQ(query.column_int64(0), id);
    EXPECT_EQ(query.column_text(1), "hello");
    EXPECT_FALSE(query.step());
}

TEST(Database, StatementCanBeReset) {
    auto db = open_memory();
    db.execute("CREATE TABLE nums (n INTEGER)");
    auto insert = db.prepare("INSERT INTO nums(n) VALUES (?)");
    insert.bind(1, std::int64_t{1});
    EXPECT_FALSE(insert.step());
    insert.reset();
    insert.bind(1, std::int64_t{2});
    EXPECT_FALSE(insert.step());

    auto count = db.prepare("SELECT COUNT(*) FROM nums");
    ASSERT_TRUE(count.step());
    EXPECT_EQ(count.column_int64(0), 2);
}

TEST(Database, TransactionRollsBackWithoutCommit) {
    auto db = open_memory();
    db.execute("CREATE TABLE nums (n INTEGER)");
    {
        sqlitepp::Transaction transaction(db);
        auto insert = db.prepare("INSERT INTO nums(n) VALUES (?)");
        insert.bind(1, std::int64_t{7});
        EXPECT_FALSE(insert.step());
    }
    auto count = db.prepare("SELECT COUNT(*) FROM nums");
    ASSERT_TRUE(count.step());
    EXPECT_EQ(count.column_int64(0), 0);
}

TEST(Database, TransactionCommitKeepsTheRow) {
    auto db = open_memory();
    db.execute("CREATE TABLE nums (n INTEGER)");
    {
        sqlitepp::Transaction transaction(db);
        auto insert = db.prepare("INSERT INTO nums(n) VALUES (?)");
        insert.bind(1, std::int64_t{7});
        EXPECT_FALSE(insert.step());
        transaction.commit();
    }
    auto count = db.prepare("SELECT COUNT(*) FROM nums");
    ASSERT_TRUE(count.step());
    EXPECT_EQ(count.column_int64(0), 1);
}

TEST(Database, ForeignKeysCascade) {
    auto db = open_memory();
    db.execute("CREATE TABLE parent (id INTEGER PRIMARY KEY)");
    db.execute("CREATE TABLE child ("
               "id INTEGER PRIMARY KEY,"
               "parent_id INTEGER NOT NULL REFERENCES parent(id) ON DELETE CASCADE)");
    db.execute("INSERT INTO parent(id) VALUES (1)");
    db.execute("INSERT INTO child(parent_id) VALUES (1)");
    db.execute("DELETE FROM parent WHERE id = 1");
    auto count = db.prepare("SELECT COUNT(*) FROM child");
    ASSERT_TRUE(count.step());
    EXPECT_EQ(count.column_int64(0), 0);
}

TEST(Database, BadSqlThrows) {
    auto db = open_memory();
    EXPECT_THROW(db.execute("THIS IS NOT SQL"), sqlitepp::Error);
    try {
        db.execute("THIS IS NOT SQL");
        FAIL() << "expected sqlitepp::Error";
    } catch (const sqlitepp::Error& error) {
        EXPECT_NE(error.code(), 0);
        EXPECT_FALSE(std::string(error.what()).empty());
    }
}

TEST(Database, MigrationIsIdempotentAndOrdered) {
    auto db = open_memory();
    db.migrate(1, "CREATE TABLE widgets (id INTEGER PRIMARY KEY)");
    db.migrate(1, "CREATE TABLE widgets (id INTEGER PRIMARY KEY)");
    db.migrate(2, "ALTER TABLE widgets ADD COLUMN name TEXT NOT NULL DEFAULT ''");
    EXPECT_THROW(db.migrate(4, "CREATE TABLE skipped (id INTEGER)"), sqlitepp::Error);

    auto columns = db.prepare("SELECT COUNT(*) FROM pragma_table_info('widgets')");
    ASSERT_TRUE(columns.step());
    EXPECT_EQ(columns.column_int64(0), 2);

    auto version = db.prepare("SELECT MAX(version) FROM schema_migrations");
    ASSERT_TRUE(version.step());
    EXPECT_EQ(version.column_int64(0), 2);
}

TEST(Database, MovedDatabaseStillWorks) {
    auto original = open_memory();
    auto moved = std::move(original);
    moved.execute("CREATE TABLE t (id INTEGER)");
    moved.execute("INSERT INTO t(id) VALUES (1)");
    auto count = moved.prepare("SELECT COUNT(*) FROM t");
    ASSERT_TRUE(count.step());
    EXPECT_EQ(count.column_int64(0), 1);
}

TEST(Database, NullTextIsEmpty) {
    auto db = open_memory();
    db.execute("CREATE TABLE t (body TEXT)");
    db.execute("INSERT INTO t(body) VALUES (NULL)");
    auto query = db.prepare("SELECT body FROM t");
    ASSERT_TRUE(query.step());
    EXPECT_TRUE(query.column_is_null(0));
    EXPECT_EQ(query.column_text(0), "");
}

TEST(Database, ColumnIndexIsChecked) {
    auto db = open_memory();
    db.execute("CREATE TABLE t (n INTEGER)");
    db.execute("INSERT INTO t(n) VALUES (1)");
    auto query = db.prepare("SELECT n FROM t");
    ASSERT_TRUE(query.step());
    EXPECT_THROW(static_cast<void>(query.column_int64(3)), sqlitepp::Error);
}
