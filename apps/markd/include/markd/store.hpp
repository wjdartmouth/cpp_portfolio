#pragma once

#include "markd/result.hpp"
#include "sqlitepp/database.hpp"

#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace markd {

struct Bookmark {
    std::string id;
    std::string url;
    std::string title;
    std::string notes;
    std::vector<std::string> tags;
    std::string created_at;
    std::string updated_at;
};

struct NewBookmark {
    std::string url;
    std::string title;
    std::string notes;
    std::vector<std::string> tags;
};

struct BookmarkPatch {
    std::optional<std::string> url;
    std::optional<std::string> title;
    std::optional<std::string> notes;
    std::optional<std::vector<std::string>> tags;
};

struct ListQuery {
    std::string text;
    std::string tag;
    int limit = 20;
    std::string cursor;
};

struct Page {
    std::vector<Bookmark> items;
    std::optional<std::string> next_cursor;
};

void migrate(sqlitepp::Database& db);

// One connection, guarded by a mutex. markd does not keep a pool: a personal
// bookmark store spends its time in the HTTP layer, not in SQLite.
class BookmarkStore {
public:
    explicit BookmarkStore(sqlitepp::Database& db);

    [[nodiscard]] Result<Bookmark> create(const NewBookmark& bookmark);
    [[nodiscard]] Result<Bookmark> get(std::string_view id) const;
    [[nodiscard]] Result<Page> list(const ListQuery& query) const;
    [[nodiscard]] Result<Bookmark> update(std::string_view id, const BookmarkPatch& patch);
    [[nodiscard]] Result<void> remove(std::string_view id);
    void ping() const;

private:
    sqlitepp::Database& db_;
    mutable std::mutex mutex_;

    [[nodiscard]] Result<Bookmark> get_locked(std::string_view id) const;
    void attach_tags(std::vector<Bookmark>& bookmarks) const;
};

} // namespace markd
