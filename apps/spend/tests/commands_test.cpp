#include "spend/commands.hpp"

#include <filesystem>
#include <format>
#include <gtest/gtest.h>
#include <random>
#include <sstream>
#include <string>

namespace {

class TempDb {
public:
    TempDb() {
        std::mt19937 rng{std::random_device{}()};
        std::uniform_int_distribution<int> dist(0, 1'000'000'000);
        directory_ =
            std::filesystem::temp_directory_path() / std::format("spend-test-{}", dist(rng));
        std::filesystem::create_directories(directory_);
        path_ = (directory_ / "spend.db").string();
    }

    ~TempDb() {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    TempDb(const TempDb&) = delete;
    TempDb& operator=(const TempDb&) = delete;

    [[nodiscard]] const std::string& path() const { return path_; }

private:
    std::filesystem::path directory_;
    std::string path_;
};

} // namespace

TEST(Commands, AddListSummaryAndExport) {
    TempDb db;
    std::ostringstream out;
    std::ostringstream err;
    const spend::Environment env;
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "add", "4.75", "bus", "-c", "transit", "-d",
                          "2026-11-12"},
                         env, out, err),
              0);
    EXPECT_NE(out.str().find("added"), std::string::npos);
    EXPECT_EQ(err.str(), "");

    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "add", "12", "lunch", "--category", "Food",
                          "--date", "2026-11-13", "--currency", "eur"},
                         env, out, err),
              0);

    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "list", "--month", "2026-11"}, env, out, err),
              0);
    EXPECT_NE(out.str().find("bus"), std::string::npos);
    EXPECT_NE(out.str().find("food"), std::string::npos);
    EXPECT_NE(out.str().find("EUR"), std::string::npos);

    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "summary", "--from", "2026-11-01", "--to",
                          "2026-11-30"},
                         env, out, err),
              0);
    EXPECT_NE(out.str().find("transit"), std::string::npos);
    EXPECT_NE(out.str().find("4.75"), std::string::npos);
    EXPECT_NE(out.str().find("12.00"), std::string::npos);

    out.str("");
    out.clear();
    EXPECT_EQ(
        spend::run({"spend", "--db", db.path(), "export", "--category", "transit"}, env, out, err),
        0);
    EXPECT_NE(out.str().find("id,spent_on,category,amount,currency,note,created_at\n"),
              std::string::npos);
    EXPECT_NE(out.str().find("bus"), std::string::npos);
    EXPECT_EQ(out.str().find("lunch"), std::string::npos);
}

TEST(Commands, RejectsBadInputAndMissingIds) {
    TempDb db;
    std::ostringstream out;
    std::ostringstream err;
    const spend::Environment env;
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "add", "1.234", "nope"}, env, out, err), 2);
    EXPECT_NE(err.str().find("amount"), std::string::npos);

    err.str("");
    err.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "add", "5", "coffee", "--month", "2026-11"},
                         env, out, err),
              2);

    err.str("");
    err.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "remove", "4"}, env, out, err), 1);
    EXPECT_NE(err.str().find("no expense"), std::string::npos);
}

TEST(Commands, EditAndHelp) {
    TempDb db;
    std::ostringstream out;
    std::ostringstream err;
    const spend::Environment env;
    ASSERT_EQ(spend::run({"spend", "--db", db.path(), "add", "5.00", "coffee", "-d", "2026-11-02"},
                         env, out, err),
              0);
    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "edit", "1", "--amount", "6.25", "--note",
                          "pour over", "--category", "Cafe"},
                         env, out, err),
              0);
    EXPECT_NE(out.str().find("updated"), std::string::npos);
    EXPECT_NE(out.str().find("6.25"), std::string::npos);
    EXPECT_NE(out.str().find("cafe"), std::string::npos);

    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "--help"}, env, out, err), 0);
    const auto help = out.str() + err.str();
    EXPECT_NE(help.find("summary"), std::string::npos);

    EXPECT_EQ(spend::run({"spend", "--db", db.path(), "categories"}, env, out, err), 0);
}

TEST(Commands, DatabaseComesFromTheEnvironmentWhenTheFlagIsOmitted) {
    TempDb db;
    std::ostringstream out;
    std::ostringstream err;
    spend::Environment env;
    env.database = db.path();
    EXPECT_EQ(spend::run({"spend", "add", "3.00", "tea", "-d", "2026-11-04"}, env, out, err), 0);
    out.str("");
    out.clear();
    EXPECT_EQ(spend::run({"spend", "list"}, env, out, err), 0);
    EXPECT_NE(out.str().find("tea"), std::string::npos);
}
