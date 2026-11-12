#include "markd/store.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <format>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace markd {
namespace {

constexpr std::string_view kSchema = R"sql(
CREATE TABLE bookmarks (
  id TEXT PRIMARY KEY,
  url TEXT NOT NULL,
  title TEXT NOT NULL,
  notes TEXT NOT NULL DEFAULT '',
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);
CREATE TABLE bookmark_tags (
  bookmark_id TEXT NOT NULL,
  tag TEXT NOT NULL,
  PRIMARY KEY (bookmark_id, tag),
  FOREIGN KEY (bookmark_id) REFERENCES bookmarks(id) ON DELETE CASCADE
);
CREATE INDEX idx_bookmarks_created ON bookmarks (created_at DESC, id DESC);
CREATE INDEX idx_bookmark_tags_tag ON bookmark_tags (tag);
)sql";

constexpr std::string_view kListSql = R"sql(
SELECT id, url, title, notes, created_at, updated_at
FROM bookmarks
WHERE (? = 0 OR id IN (SELECT bookmark_id FROM bookmark_tags WHERE tag = ?))
  AND (? = 0 OR url LIKE ? ESCAPE '\' OR title LIKE ? ESCAPE '\' OR notes LIKE ? ESCAPE '\')
  AND (? = 0 OR created_at < ? OR (created_at = ? AND id < ?))
ORDER BY created_at DESC, id DESC
LIMIT ?
)sql";

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

Error invalid(std::string message) {
    return Error{"invalid_argument", std::move(message)};
}

Error missing(std::string message) {
    return Error{"not_found", std::move(message)};
}

std::string utc_now() {
    const auto now = std::chrono::system_clock::now();
    const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
    const auto micros =
        std::chrono::duration_cast<std::chrono::microseconds>(now - seconds).count();
    return std::format("{:%Y-%m-%dT%H:%M:%S}.{:06}Z", seconds, micros);
}

std::string make_id() {
    std::array<std::uint8_t, 16> bytes{};
    std::random_device device;
    std::uniform_int_distribution<int> dist(0, 255);
    for (auto& byte : bytes) {
        byte = static_cast<std::uint8_t>(dist(device));
    }
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0F) | 0x40);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3F) | 0x80);
    constexpr char kHex[] = "0123456789abcdef";
    constexpr int kGroups[] = {4, 2, 2, 2, 6};
    std::string out;
    out.reserve(36);
    std::size_t index = 0;
    for (int group = 0; group < 5; ++group) {
        if (group != 0) {
            out.push_back('-');
        }
        for (int byte = 0; byte < kGroups[group]; ++byte) {
            out.push_back(kHex[bytes[index] >> 4]);
            out.push_back(kHex[bytes[index] & 0x0F]);
            ++index;
        }
    }
    return out;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

std::optional<std::string> normalize_url(std::string_view text, std::string& error) {
    const auto url = trim(text);
    if (url.empty() || url.size() > 2048) {
        error = "url must be 1..2048 characters";
        return std::nullopt;
    }
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7F) {
            error = "url contains whitespace or control characters";
            return std::nullopt;
        }
    }
    const auto scheme = url.find("://");
    if (scheme == std::string_view::npos) {
        error = "url must use http or https";
        return std::nullopt;
    }
    auto scheme_text = std::string(url.substr(0, scheme));
    for (char& c : scheme_text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (scheme_text != "http" && scheme_text != "https") {
        error = "url must use http or https";
        return std::nullopt;
    }
    const auto rest = url.substr(scheme + 3);
    if (rest.empty()) {
        error = "url is missing a host";
        return std::nullopt;
    }
    const auto slash = rest.find('/');
    const auto host = slash == std::string_view::npos ? rest : rest.substr(0, slash);
    if (host.empty() || host.front() == '.') {
        error = "url is missing a host";
        return std::nullopt;
    }
    return std::string(url);
}

std::optional<std::string> normalize_title(std::string_view text, std::string& error) {
    const auto title = trim(text);
    if (title.empty() || title.size() > 300) {
        error = "title must be 1..300 characters";
        return std::nullopt;
    }
    return std::string(title);
}

std::optional<std::string> normalize_notes(std::string_view text, std::string& error) {
    const auto notes = trim(text);
    if (notes.size() > 8000) {
        error = "notes must be at most 8000 characters";
        return std::nullopt;
    }
    return std::string(notes);
}

std::optional<std::vector<std::string>> normalize_tags(const std::vector<std::string>& tags,
                                                       std::string& error) {
    if (tags.size() > 20) {
        error = "a bookmark can have at most 20 tags";
        return std::nullopt;
    }
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    for (const auto& raw : tags) {
        std::string tag;
        tag.reserve(raw.size());
        for (unsigned char c : raw) {
            if (std::isalnum(c) != 0) {
                tag.push_back(static_cast<char>(std::tolower(c)));
            } else if (c == '-' || c == '_') {
                tag.push_back(static_cast<char>(c));
            } else if (std::isspace(c) != 0) {
                error = "tags cannot contain spaces";
                return std::nullopt;
            } else {
                error = "tags may contain letters, digits, '-' and '_'";
                return std::nullopt;
            }
        }
        if (tag.empty() || tag.size() > 40) {
            error = "each tag must be 1..40 characters";
            return std::nullopt;
        }
        if (seen.insert(tag).second) {
            out.push_back(std::move(tag));
        }
    }
    std::ranges::sort(out);
    return out;
}

std::string like_contains(std::string_view text) {
    std::string pattern;
    pattern.reserve(text.size() + 2);
    pattern.push_back('%');
    for (char c : text) {
        if (c == '%' || c == '_' || c == '\\') {
            pattern.push_back('\\');
        }
        pattern.push_back(c);
    }
    pattern.push_back('%');
    return pattern;
}

std::string base64url_encode(std::string_view input) {
    std::string out;
    out.reserve((input.size() + 2) / 3 * 4);
    std::uint32_t bits = 0;
    int count = 0;
    for (unsigned char byte : input) {
        bits = (bits << 8) | byte;
        count += 8;
        while (count >= 6) {
            count -= 6;
            out.push_back(kBase64[(bits >> count) & 0x3F]);
        }
    }
    if (count > 0) {
        out.push_back(kBase64[(bits << (6 - count)) & 0x3F]);
    }
    return out;
}

int base64_value(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '-') {
        return 62;
    }
    if (c == '_') {
        return 63;
    }
    return -1;
}

std::optional<std::string> base64url_decode(std::string_view input) {
    std::string out;
    int bits = 0;
    int count = 0;
    for (unsigned char c : input) {
        const int value = base64_value(c);
        if (value < 0) {
            return std::nullopt;
        }
        bits = (bits << 6) | value;
        count += 6;
        if (count >= 8) {
            count -= 8;
            out.push_back(static_cast<char>((bits >> count) & 0xFF));
        }
    }
    return out;
}

std::string encode_cursor(std::string_view created_at, std::string_view id) {
    return base64url_encode(std::string(created_at) + "\n" + std::string(id));
}

struct Cursor {
    std::string created_at;
    std::string id;
};

std::optional<Cursor> decode_cursor(std::string_view text) {
    const auto decoded = base64url_decode(text);
    if (!decoded) {
        return std::nullopt;
    }
    const auto split = decoded->find('\n');
    if (split == std::string::npos || decoded->find('\n', split + 1) != std::string::npos) {
        return std::nullopt;
    }
    Cursor cursor;
    cursor.created_at = decoded->substr(0, split);
    cursor.id = decoded->substr(split + 1);
    if (cursor.created_at.empty() || cursor.id.empty() || cursor.id.size() > 64) {
        return std::nullopt;
    }
    return cursor;
}

Bookmark read_bookmark(sqlitepp::Statement& statement) {
    Bookmark bookmark;
    bookmark.id = statement.column_text(0);
    bookmark.url = statement.column_text(1);
    bookmark.title = statement.column_text(2);
    bookmark.notes = statement.column_text(3);
    bookmark.created_at = statement.column_text(4);
    bookmark.updated_at = statement.column_text(5);
    return bookmark;
}

} // namespace

void migrate(sqlitepp::Database& db) {
    db.migrate(1, kSchema);
}

BookmarkStore::BookmarkStore(sqlitepp::Database& db) : db_(db) {}

void BookmarkStore::attach_tags(std::vector<Bookmark>& bookmarks) const {
    if (bookmarks.empty()) {
        return;
    }
    std::string sql = "SELECT bookmark_id, tag FROM bookmark_tags WHERE bookmark_id IN (";
    for (std::size_t i = 0; i < bookmarks.size(); ++i) {
        if (i != 0) {
            sql += ", ";
        }
        sql += "?";
    }
    sql += ") ORDER BY tag ASC";
    auto statement = db_.prepare(sql);
    for (std::size_t i = 0; i < bookmarks.size(); ++i) {
        statement.bind(static_cast<int>(i + 1), bookmarks[i].id);
    }
    std::unordered_map<std::string, std::vector<std::string>> tags;
    while (statement.step()) {
        tags[statement.column_text(0)].push_back(statement.column_text(1));
    }
    for (auto& bookmark : bookmarks) {
        bookmark.tags = std::move(tags[bookmark.id]);
    }
}

Result<Bookmark> BookmarkStore::get_locked(std::string_view id) const {
    if (id.empty() || id.size() > 64) {
        return failure(invalid("bookmark id is invalid"));
    }
    auto statement = db_.prepare(
        "SELECT id, url, title, notes, created_at, updated_at FROM bookmarks WHERE id = ?");
    statement.bind(1, id);
    if (!statement.step()) {
        return failure(missing("bookmark not found"));
    }
    std::vector<Bookmark> rows;
    rows.push_back(read_bookmark(statement));
    attach_tags(rows);
    return rows.front();
}

Result<Bookmark> BookmarkStore::create(const NewBookmark& input) {
    std::string error;
    auto url = normalize_url(input.url, error);
    if (!url) {
        return failure(invalid(std::move(error)));
    }
    auto title = normalize_title(input.title, error);
    if (!title) {
        return failure(invalid(std::move(error)));
    }
    auto notes = normalize_notes(input.notes, error);
    if (!notes) {
        return failure(invalid(std::move(error)));
    }
    auto tags = normalize_tags(input.tags, error);
    if (!tags) {
        return failure(invalid(std::move(error)));
    }

    std::lock_guard lock(mutex_);
    const auto id = make_id();
    const auto now = utc_now();
    sqlitepp::Transaction transaction(db_);
    {
        auto statement =
            db_.prepare("INSERT INTO bookmarks(id, url, title, notes, created_at, updated_at) "
                        "VALUES (?, ?, ?, ?, ?, ?)");
        statement.bind(1, id);
        statement.bind(2, *url);
        statement.bind(3, *title);
        statement.bind(4, *notes);
        statement.bind(5, now);
        statement.bind(6, now);
        if (statement.step()) {
            throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from insert");
        }
    }
    for (const auto& tag : *tags) {
        auto statement = db_.prepare("INSERT INTO bookmark_tags(bookmark_id, tag) VALUES (?, ?)");
        statement.bind(1, id);
        statement.bind(2, tag);
        if (statement.step()) {
            throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from tag insert");
        }
    }
    transaction.commit();
    return get_locked(id);
}

Result<Bookmark> BookmarkStore::get(std::string_view id) const {
    std::lock_guard lock(mutex_);
    return get_locked(id);
}

Result<Page> BookmarkStore::list(const ListQuery& query) const {
    if (query.limit < 1 || query.limit > 100) {
        return failure(invalid("limit must be between 1 and 100"));
    }
    if (query.text.size() > 200) {
        return failure(invalid("search text is too long"));
    }
    std::string tag;
    if (!query.tag.empty()) {
        std::string error;
        auto tags = normalize_tags(std::vector<std::string>{query.tag}, error);
        if (!tags || tags->size() != 1) {
            return failure(invalid(error.empty() ? "invalid tag" : error));
        }
        tag = tags->front();
    }
    Cursor cursor;
    const bool has_cursor = !query.cursor.empty();
    if (has_cursor) {
        auto decoded = decode_cursor(query.cursor);
        if (!decoded) {
            return failure(invalid("cursor is invalid"));
        }
        cursor = std::move(*decoded);
    }

    std::lock_guard lock(mutex_);
    auto statement = db_.prepare(kListSql);
    const std::string pattern = query.text.empty() ? std::string{} : like_contains(query.text);
    statement.bind(1, tag.empty() ? std::int64_t{0} : std::int64_t{1});
    statement.bind(2, tag);
    statement.bind(3, query.text.empty() ? std::int64_t{0} : std::int64_t{1});
    statement.bind(4, pattern);
    statement.bind(5, pattern);
    statement.bind(6, pattern);
    statement.bind(7, has_cursor ? std::int64_t{1} : std::int64_t{0});
    statement.bind(8, cursor.created_at);
    statement.bind(9, cursor.created_at);
    statement.bind(10, cursor.id);
    statement.bind(11, static_cast<std::int64_t>(query.limit) + 1);

    Page page;
    while (statement.step()) {
        page.items.push_back(read_bookmark(statement));
    }
    const bool more = page.items.size() > static_cast<std::size_t>(query.limit);
    if (more) {
        page.items.pop_back();
    }
    attach_tags(page.items);
    if (more && !page.items.empty()) {
        const auto& last = page.items.back();
        page.next_cursor = encode_cursor(last.created_at, last.id);
    }
    return page;
}

Result<Bookmark> BookmarkStore::update(std::string_view id, const BookmarkPatch& patch) {
    std::string error;
    std::optional<std::string> url;
    std::optional<std::string> title;
    std::optional<std::string> notes;
    std::optional<std::vector<std::string>> tags;
    if (patch.url) {
        url = normalize_url(*patch.url, error);
        if (!url) {
            return failure(invalid(std::move(error)));
        }
    }
    if (patch.title) {
        title = normalize_title(*patch.title, error);
        if (!title) {
            return failure(invalid(std::move(error)));
        }
    }
    if (patch.notes) {
        notes = normalize_notes(*patch.notes, error);
        if (!notes) {
            return failure(invalid(std::move(error)));
        }
    }
    if (patch.tags) {
        tags = normalize_tags(*patch.tags, error);
        if (!tags) {
            return failure(invalid(std::move(error)));
        }
    }

    std::lock_guard lock(mutex_);
    auto existing = get_locked(id);
    if (!existing) {
        return existing;
    }
    if (!url && !title && !notes && !tags) {
        return existing;
    }

    sqlitepp::Transaction transaction(db_);
    {
        auto statement = db_.prepare(
            "UPDATE bookmarks SET url = ?, title = ?, notes = ?, updated_at = ? WHERE id = ?");
        statement.bind(1, url ? *url : existing->url);
        statement.bind(2, title ? *title : existing->title);
        statement.bind(3, notes ? *notes : existing->notes);
        statement.bind(4, utc_now());
        statement.bind(5, existing->id);
        if (statement.step()) {
            throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from update");
        }
    }
    if (tags) {
        auto remove_tags = db_.prepare("DELETE FROM bookmark_tags WHERE bookmark_id = ?");
        remove_tags.bind(1, existing->id);
        if (remove_tags.step()) {
            throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from tag delete");
        }
        for (const auto& tag : *tags) {
            auto insert = db_.prepare("INSERT INTO bookmark_tags(bookmark_id, tag) VALUES (?, ?)");
            insert.bind(1, existing->id);
            insert.bind(2, tag);
            if (insert.step()) {
                throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from tag insert");
            }
        }
    }
    transaction.commit();
    return get_locked(existing->id);
}

Result<void> BookmarkStore::remove(std::string_view id) {
    if (id.empty() || id.size() > 64) {
        return failure(invalid("bookmark id is invalid"));
    }
    std::lock_guard lock(mutex_);
    auto statement = db_.prepare("DELETE FROM bookmarks WHERE id = ?");
    statement.bind(1, id);
    if (statement.step()) {
        throw sqlitepp::Error(SQLITE_ERROR, "unexpected row from delete");
    }
    if (db_.changes() == 0) {
        return failure(missing("bookmark not found"));
    }
    return {};
}

void BookmarkStore::ping() const {
    std::lock_guard lock(mutex_);
    auto statement = db_.prepare("SELECT 1");
    if (!statement.step() || statement.column_int64(0) != 1) {
        throw sqlitepp::Error(SQLITE_ERROR, "readiness check failed");
    }
}

} // namespace markd
