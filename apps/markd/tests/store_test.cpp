#include "markd/store.hpp"

#include <atomic>
#include <gtest/gtest.h>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

sqlitepp::Database memory_db() {
    auto db = sqlitepp::Database::memory();
    markd::migrate(db);
    markd::migrate(db);
    return db;
}

markd::NewBookmark sample(std::string url, std::string title, std::vector<std::string> tags = {}) {
    markd::NewBookmark bookmark;
    bookmark.url = std::move(url);
    bookmark.title = std::move(title);
    bookmark.tags = std::move(tags);
    return bookmark;
}

} // namespace

TEST(BookmarkStore, CreatesReadsAndNormalizesTags) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    auto created =
        store.create(sample("https://example.com/a", "  Example  ", {"Cpp", "cpp", "web"}));
    ASSERT_TRUE(created);
    EXPECT_EQ(created->url, "https://example.com/a");
    EXPECT_EQ(created->title, "Example");
    EXPECT_EQ(created->tags, (std::vector<std::string>{"cpp", "web"}));
    EXPECT_EQ(created->id.size(), 36u);

    auto loaded = store.get(created->id);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->title, "Example");
    EXPECT_FALSE(store.get("missing-id"));
    EXPECT_EQ(store.get("missing-id").error().code, "not_found");
}

TEST(BookmarkStore, RejectsBadUrlsAndTags) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    auto ftp = store.create(sample("ftp://example.com", "nope"));
    EXPECT_FALSE(ftp);
    EXPECT_EQ(ftp.error().code, "invalid_argument");
    auto blank = store.create(sample("https://example.com", "   "));
    EXPECT_FALSE(blank);
    auto spaced = store.create(sample("https://example.com", "ok", {"web dev"}));
    EXPECT_FALSE(spaced);
}

TEST(BookmarkStore, SearchEscapesLikeWildcardsAndFiltersTags) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    ASSERT_TRUE(store.create(sample("https://example.com/100", "100% done", {"work"})));
    ASSERT_TRUE(store.create(sample("https://example.com/other", "notes", {"home"})));

    markd::ListQuery percent;
    percent.text = "100%";
    auto found = store.list(percent);
    ASSERT_TRUE(found);
    ASSERT_EQ(found->items.size(), 1u);
    EXPECT_EQ(found->items[0].title, "100% done");

    markd::ListQuery tag;
    tag.tag = "HOME";
    auto home = store.list(tag);
    ASSERT_TRUE(home);
    ASSERT_EQ(home->items.size(), 1u);
    EXPECT_EQ(home->items[0].title, "notes");

    markd::ListQuery bad_tag;
    bad_tag.tag = "c++";
    EXPECT_FALSE(store.list(bad_tag));
}

TEST(BookmarkStore, PaginatesWithoutOverlap) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(store.create(
            sample("https://example.com/" + std::to_string(i), "Item " + std::to_string(i))));
    }
    std::set<std::string> seen;
    markd::ListQuery query;
    query.limit = 2;
    for (int page = 0; page < 4; ++page) {
        auto result = store.list(query);
        ASSERT_TRUE(result);
        for (const auto& item : result->items) {
            EXPECT_TRUE(seen.insert(item.id).second);
        }
        if (!result->next_cursor) {
            break;
        }
        query.cursor = *result->next_cursor;
    }
    EXPECT_EQ(seen.size(), 5u);
    auto bad = store.list(markd::ListQuery{.text = {}, .tag = {}, .limit = 2, .cursor = "%%%"});
    EXPECT_FALSE(bad);
}

TEST(BookmarkStore, UpdateReplacesOnlyProvidedFields) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    auto created = store.create(sample("https://example.com", "Old", {"a", "b"}));
    ASSERT_TRUE(created);

    auto unchanged = store.update(created->id, {});
    ASSERT_TRUE(unchanged);
    EXPECT_EQ(unchanged->title, "Old");
    EXPECT_EQ(unchanged->updated_at, created->updated_at);

    markd::BookmarkPatch patch;
    patch.title = "New";
    patch.tags = std::vector<std::string>{"z"};
    auto updated = store.update(created->id, patch);
    ASSERT_TRUE(updated);
    EXPECT_EQ(updated->title, "New");
    EXPECT_EQ(updated->url, "https://example.com");
    EXPECT_EQ(updated->tags, (std::vector<std::string>{"z"}));

    patch = {};
    patch.tags = std::vector<std::string>{};
    auto cleared = store.update(created->id, patch);
    ASSERT_TRUE(cleared);
    EXPECT_TRUE(cleared->tags.empty());

    ASSERT_TRUE(store.remove(created->id));
    EXPECT_FALSE(store.remove(created->id));
    EXPECT_FALSE(store.get(created->id));
}

TEST(BookmarkStore, ConcurrentCreatesAreAllVisible) {
    auto db = memory_db();
    markd::BookmarkStore store(db);
    constexpr int kThreads = 8;
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([&, i] {
            auto created = store.create(
                sample("https://example.com/" + std::to_string(i), "Title " + std::to_string(i)));
            if (!created) {
                ++failures;
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(failures.load(), 0);
    auto page = store.list(markd::ListQuery{});
    ASSERT_TRUE(page);
    EXPECT_EQ(page->items.size(), static_cast<std::size_t>(kThreads));
}
