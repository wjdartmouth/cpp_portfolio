#include "markd/server.hpp"

#include <chrono>
#include <gtest/gtest.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

class RunningServer {
public:
    RunningServer() {
        spdlog::set_level(spdlog::level::err);
        db_ = std::make_unique<sqlitepp::Database>(sqlitepp::Database::memory());
        markd::migrate(*db_);
        store_ = std::make_unique<markd::BookmarkStore>(*db_);
        server_.set_payload_max_length(64 * 1024);
        markd::mount(server_, *store_);
        port_ = server_.bind_to_any_port("127.0.0.1");
        if (port_ <= 0) {
            throw std::runtime_error("test server failed to bind");
        }
        thread_ = std::thread([this] { server_.listen_after_bind(); });
        for (int attempt = 0; attempt < 50; ++attempt) {
            httplib::Client probe("127.0.0.1", port_);
            probe.set_connection_timeout(std::chrono::milliseconds(200));
            if (probe.Get("/health")) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        throw std::runtime_error("test server did not accept connections");
    }

    ~RunningServer() {
        server_.stop();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    RunningServer(const RunningServer&) = delete;
    RunningServer& operator=(const RunningServer&) = delete;

    [[nodiscard]] httplib::Client client() const {
        httplib::Client http("127.0.0.1", port_);
        http.set_connection_timeout(std::chrono::seconds(2));
        http.set_read_timeout(std::chrono::seconds(2));
        http.set_write_timeout(std::chrono::seconds(2));
        return http;
    }

private:
    std::unique_ptr<sqlitepp::Database> db_;
    std::unique_ptr<markd::BookmarkStore> store_;
    httplib::Server server_;
    int port_ = 0;
    std::thread thread_;
};

} // namespace

TEST(Server, HealthReadyAndRequestId) {
    RunningServer server;
    auto http = server.client();
    auto health = http.Get("/health");
    ASSERT_TRUE(health);
    EXPECT_EQ(health->status, 200);
    EXPECT_EQ(nlohmann::json::parse(health->body).at("status"), "ok");
    EXPECT_FALSE(health->get_header_value("X-Request-Id").empty());

    httplib::Headers headers{{"X-Request-Id", "abc_123"}};
    auto ready = http.Get("/ready", headers);
    ASSERT_TRUE(ready);
    EXPECT_EQ(ready->status, 200);
    EXPECT_EQ(ready->get_header_value("X-Request-Id"), "abc_123");
}

TEST(Server, BookmarkLifecycle) {
    RunningServer server;
    auto http = server.client();
    const std::string body = R"({
    "url": "https://en.cppreference.com",
    "title": "cppreference",
    "notes": "language reference",
    "tags": ["Cpp", "docs"]
  })";
    auto created = http.Post("/v1/bookmarks", body, "application/json");
    ASSERT_TRUE(created);
    EXPECT_EQ(created->status, 201);
    const auto json = nlohmann::json::parse(created->body);
    const auto id = json.at("id").get<std::string>();
    EXPECT_EQ(json.at("tags"), nlohmann::json::parse(R"(["cpp","docs"])"));
    EXPECT_EQ(created->get_header_value("Location"), "/v1/bookmarks/" + id);

    auto fetched = http.Get("/v1/bookmarks/" + id);
    ASSERT_TRUE(fetched);
    EXPECT_EQ(fetched->status, 200);
    EXPECT_EQ(nlohmann::json::parse(fetched->body).at("title"), "cppreference");

    auto listed = http.Get("/v1/bookmarks?tag=docs&q=cpp");
    ASSERT_TRUE(listed);
    EXPECT_EQ(listed->status, 200);
    EXPECT_EQ(nlohmann::json::parse(listed->body).at("items").size(), 1);

    auto patched =
        http.Patch("/v1/bookmarks/" + id, R"({"title":"Reference","tags":[]})", "application/json");
    ASSERT_TRUE(patched);
    EXPECT_EQ(patched->status, 200);
    EXPECT_EQ(nlohmann::json::parse(patched->body).at("title"), "Reference");
    EXPECT_TRUE(nlohmann::json::parse(patched->body).at("tags").empty());

    auto removed = http.Delete("/v1/bookmarks/" + id);
    ASSERT_TRUE(removed);
    EXPECT_EQ(removed->status, 204);
    auto missing = http.Get("/v1/bookmarks/" + id);
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);
    EXPECT_EQ(nlohmann::json::parse(missing->body).at("error").at("code"), "not_found");
}

TEST(Server, RejectsBadJsonAndUnknownRoutes) {
    RunningServer server;
    auto http = server.client();
    auto malformed = http.Post("/v1/bookmarks", "{", "application/json");
    ASSERT_TRUE(malformed);
    EXPECT_EQ(malformed->status, 400);

    auto missing_title =
        http.Post("/v1/bookmarks", R"({"url":"https://example.com"})", "application/json");
    ASSERT_TRUE(missing_title);
    EXPECT_EQ(missing_title->status, 400);

    auto text = http.Post("/v1/bookmarks", "{}", "text/plain");
    ASSERT_TRUE(text);
    EXPECT_EQ(text->status, 400);

    auto missing = http.Get("/v1/nope");
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);
    EXPECT_EQ(nlohmann::json::parse(missing->body).at("error").at("code"), "not_found");
}

TEST(Server, PaginatesOverHttp) {
    RunningServer server;
    auto http = server.client();
    for (int i = 0; i < 3; ++i) {
        const auto body = std::string(R"({"url":"https://example.com/)") + std::to_string(i) +
                          R"(","title":"Item )" + std::to_string(i) + R"("})";
        auto created = http.Post("/v1/bookmarks", body, "application/json");
        ASSERT_TRUE(created);
        EXPECT_EQ(created->status, 201);
    }
    auto first = http.Get("/v1/bookmarks?limit=2");
    ASSERT_TRUE(first);
    const auto page = nlohmann::json::parse(first->body);
    EXPECT_EQ(page.at("items").size(), 2);
    ASSERT_TRUE(page.at("next_cursor").is_string());
    auto second =
        http.Get("/v1/bookmarks?limit=2&cursor=" + page.at("next_cursor").get<std::string>());
    ASSERT_TRUE(second);
    const auto rest = nlohmann::json::parse(second->body);
    EXPECT_EQ(rest.at("items").size(), 1);
    EXPECT_TRUE(rest.at("next_cursor").is_null());
}

TEST(ParseArgs, FlagsOverrideEnvironment) {
    std::ostringstream out;
    std::ostringstream err;
    markd::Environment environment;
    environment.host = "0.0.0.0";
    environment.port = "9090";
    environment.database = "env.db";
    auto parsed =
        markd::parse_args({"markd", "--port", "8081", "--db", "flag.db"}, environment, out, err);
    EXPECT_EQ(parsed.exit_code, 0);
    ASSERT_TRUE(parsed.config);
    EXPECT_EQ(parsed.config->host, "0.0.0.0");
    EXPECT_EQ(parsed.config->port, 8081);
    EXPECT_EQ(parsed.config->database, "flag.db");

    auto bad = markd::parse_args({"markd", "--port", "70000"}, {}, out, err);
    EXPECT_EQ(bad.exit_code, 2);
    EXPECT_FALSE(bad.config);

    out.str("");
    out.clear();
    err.str("");
    err.clear();
    auto help = markd::parse_args({"markd", "--help"}, {}, out, err);
    EXPECT_EQ(help.exit_code, 0);
    EXPECT_FALSE(help.config);
    EXPECT_NE(out.str() + err.str(), "");
}
