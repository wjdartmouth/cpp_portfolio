#include "httpget/client.hpp"
#include "httpget/options.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

class LocalServer {
public:
    LocalServer() {
        server_.new_task_queue = [] { return new httplib::ThreadPool(8); };
        server_.Get("/health", [](const httplib::Request&, httplib::Response& response) {
            response.set_content("ok", "text/plain");
        });
    }

    ~LocalServer() {
        server_.stop();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    LocalServer(const LocalServer&) = delete;
    LocalServer& operator=(const LocalServer&) = delete;

    httplib::Server& server() { return server_; }

    void start() {
        port_ = server_.bind_to_any_port("127.0.0.1");
        if (port_ <= 0) {
            throw std::runtime_error("failed to bind test server");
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
        throw std::runtime_error("test server did not start");
    }

    [[nodiscard]] std::string url(std::string path) const {
        return "http://127.0.0.1:" + std::to_string(port_) + path;
    }

private:
    httplib::Server server_;
    int port_ = 0;
    std::thread thread_;
};

httpget::Request request_for(std::string url) {
    httpget::Request request;
    request.url = std::move(url);
    return request;
}

httpget::ClientOptions fast_options() {
    httpget::ClientOptions options;
    options.timeout = std::chrono::seconds(2);
    options.connect_timeout = std::chrono::seconds(1);
    options.max_in_flight = 4;
    options.retry.max_attempts = 1;
    options.retry.initial_backoff = std::chrono::milliseconds(10);
    options.retry.max_backoff = std::chrono::milliseconds(40);
    return options;
}

} // namespace

TEST(Client, FetchesInOrderAndOverlapsSlowRequests) {
    std::atomic<int> in_flight{0};
    std::atomic<int> max_seen{0};
    LocalServer server;
    server.server().Get("/item/:id",
                        [&](const httplib::Request& request, httplib::Response& response) {
                            const int now = ++in_flight;
                            int seen = max_seen.load();
                            while (seen < now && !max_seen.compare_exchange_weak(seen, now)) {
                            }
                            if (request.path_params.at("id") == "1") {
                                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                            }
                            --in_flight;
                            response.set_content(request.path_params.at("id"), "text/plain");
                        });
    server.start();

    std::vector<httpget::Request> requests;
    for (int i = 1; i <= 4; ++i) {
        requests.push_back(request_for(server.url("/item/" + std::to_string(i))));
    }
    auto options = fast_options();
    options.max_in_flight = 4;
    httpget::Client client(options);
    const auto results = client.execute(std::move(requests));
    ASSERT_EQ(results.size(), 4u);
    EXPECT_EQ(results[0].body, "1");
    EXPECT_EQ(results[1].body, "2");
    EXPECT_EQ(results[2].body, "3");
    EXPECT_EQ(results[3].body, "4");
    EXPECT_EQ(results[0].status, 200);
    EXPECT_GE(max_seen.load(), 2);
}

TEST(Client, RetriesRetryableStatusAndHonorsRetryAfter) {
    std::atomic<int> hits{0};
    LocalServer server;
    server.server().Get("/flaky", [&](const httplib::Request&, httplib::Response& response) {
        const int n = ++hits;
        if (n < 3) {
            response.status = 503;
            response.set_header("Retry-After", "0");
            response.set_content("no", "text/plain");
            return;
        }
        response.set_content("ok", "text/plain");
    });
    server.start();

    auto options = fast_options();
    options.retry.max_attempts = 5;
    httpget::Client client(options);
    const auto results = client.execute({request_for(server.url("/flaky"))});
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].status, 200);
    EXPECT_EQ(results[0].body, "ok");
    EXPECT_EQ(results[0].attempts, 3);
    EXPECT_TRUE(results[0].error.empty());
}

TEST(Client, DoesNotRetryPostUnlessAsked) {
    std::atomic<int> hits{0};
    std::atomic<int> recoveries{0};
    LocalServer server;
    server.server().Post("/flaky", [&](const httplib::Request&, httplib::Response& response) {
        ++hits;
        response.status = 503;
        response.set_content("no", "text/plain");
    });
    server.server().Post("/recover", [&](const httplib::Request&, httplib::Response& response) {
        const int n = ++recoveries;
        if (n == 1) {
            response.status = 503;
            response.set_header("Retry-After", "0");
            return;
        }
        response.set_content("sent", "text/plain");
    });
    server.start();

    httpget::Request request;
    request.url = server.url("/flaky");
    request.method = "POST";
    request.body = "data";
    auto options = fast_options();
    options.retry.max_attempts = 4;
    httpget::Client client(options);
    const auto once = client.execute({request});
    ASSERT_EQ(once.size(), 1u);
    EXPECT_EQ(once[0].status, 503);
    EXPECT_EQ(once[0].attempts, 1);
    EXPECT_EQ(hits.load(), 1);

    options.retry.retry_non_idempotent = true;
    httpget::Client retrying(options);
    httpget::Request second = request;
    second.url = server.url("/recover");
    const auto recovered = retrying.execute({second});
    ASSERT_EQ(recovered.size(), 1u);
    EXPECT_EQ(recovered[0].status, 200);
    EXPECT_EQ(recovered[0].body, "sent");
    EXPECT_EQ(recovered[0].attempts, 2);
}

TEST(Client, TimesOutAndRejectsNonHttpUrls) {
    LocalServer server;
    server.server().Get("/slow", [](const httplib::Request&, httplib::Response& response) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        response.set_content("late", "text/plain");
    });
    server.start();

    auto options = fast_options();
    options.timeout = std::chrono::milliseconds(300);
    options.connect_timeout = std::chrono::milliseconds(200);
    httpget::Client client(options);
    const auto started = std::chrono::steady_clock::now();
    const auto timed = client.execute({request_for(server.url("/slow"))});
    const auto elapsed = std::chrono::steady_clock::now() - started;
    ASSERT_EQ(timed.size(), 1u);
    EXPECT_EQ(timed[0].status, 0);
    EXPECT_FALSE(timed[0].error.empty());
    EXPECT_LT(elapsed, std::chrono::milliseconds(1500));

    const auto blocked = client.execute({request_for("file:///etc/passwd")});
    ASSERT_EQ(blocked.size(), 1u);
    EXPECT_EQ(blocked[0].status, 0);
    EXPECT_NE(blocked[0].error.find("http"), std::string::npos);
}

TEST(Client, FollowsRedirectsSendsHeadersAndCanDropBodies) {
    LocalServer server;
    server.server().Get("/go", [&](const httplib::Request&, httplib::Response& response) {
        response.set_redirect(server.url("/land"));
    });
    server.server().Get("/land", [](const httplib::Request&, httplib::Response& response) {
        response.set_header("X-Reply", "yes");
        response.set_content("landed", "text/plain");
    });
    server.server().Get("/echo", [](const httplib::Request& request, httplib::Response& response) {
        response.set_content(request.get_header_value("X-Test"), "text/plain");
    });
    server.server().Get("/wide", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(std::string(300, 'x'), "text/plain");
    });
    server.start();

    auto options = fast_options();
    httpget::Client client(options);
    const auto redirected = client.execute({request_for(server.url("/go"))});
    ASSERT_EQ(redirected.size(), 1u);
    EXPECT_EQ(redirected[0].status, 200);
    EXPECT_EQ(redirected[0].body, "landed");
    EXPECT_NE(redirected[0].final_url.find("/land"), std::string::npos);
    bool saw_reply = false;
    for (const auto& header : redirected[0].headers) {
        if (header.name == "X-Reply" && header.value == "yes") {
            saw_reply = true;
        }
    }
    EXPECT_TRUE(saw_reply);

    httpget::Request echo;
    echo.url = server.url("/echo");
    echo.headers.push_back({"X-Test", "alpha"});
    const auto echoed = client.execute({echo});
    ASSERT_EQ(echoed.size(), 1u);
    EXPECT_EQ(echoed[0].body, "alpha");

    options.keep_bodies = false;
    options.max_response_bytes = 50;
    httpget::Client discarding(options);
    const auto dropped = discarding.execute({request_for(server.url("/wide"))});
    ASSERT_EQ(dropped.size(), 1u);
    EXPECT_EQ(dropped[0].status, 0);
    EXPECT_TRUE(dropped[0].body.empty());
    EXPECT_NE(dropped[0].error.find("maximum size"), std::string::npos);

    options.max_response_bytes = 1000;
    httpget::Client counting(options);
    const auto counted = counting.execute({request_for(server.url("/land"))});
    ASSERT_EQ(counted.size(), 1u);
    EXPECT_EQ(counted[0].status, 200);
    EXPECT_EQ(counted[0].bytes, std::string("landed").size());
    EXPECT_TRUE(counted[0].body.empty());
}

TEST(Run, JsonOutputAndSavedBody) {
    LocalServer server;
    server.server().Get("/doc", [](const httplib::Request&, httplib::Response& response) {
        response.status = 404;
        response.set_content("missing", "text/plain");
    });
    server.start();

    const auto directory = std::filesystem::temp_directory_path() / "httpget-out-test";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const auto file = directory / "body.txt";

    std::ostringstream out;
    std::ostringstream err;
    const auto url = server.url("/doc");
    EXPECT_EQ(httpget::run({"httpget", "--json", "--include-body", url}, out, err), 0);
    const auto json = nlohmann::json::parse(out.str());
    EXPECT_EQ(json[0].at("status"), 404);
    EXPECT_EQ(json[0].at("body"), "missing");

    out.str("");
    out.clear();
    EXPECT_EQ(httpget::run({"httpget", "--fail", "-o", file.string(), url}, out, err), 1);
    std::ifstream saved(file);
    std::string body;
    std::getline(saved, body);
    EXPECT_EQ(body, "missing");
    std::filesystem::remove_all(directory);
}
