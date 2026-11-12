#pragma once

#include "httpget/retry.hpp"
#include "httpget/types.hpp"

#include <chrono>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace httpget {

struct ClientOptions {
    int max_in_flight = 8;
    RetryPolicy retry{};
    std::chrono::milliseconds timeout{std::chrono::seconds(30)};
    std::chrono::milliseconds connect_timeout{std::chrono::seconds(10)};
    std::size_t max_response_bytes = 32 * 1024 * 1024;
    int max_redirects = 10;
    // When false, bodies are counted and discarded. The CLI turns this off for
    // bulk fetches that only print a summary.
    bool keep_bodies = true;
    std::string user_agent;
};

// Runs requests concurrently with libcurl's multi interface on the calling
// thread. One Client is not safe for overlapping execute() calls.
class Client {
public:
    explicit Client(ClientOptions options);
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    [[nodiscard]] std::vector<Response> execute(std::vector<Request> requests);

private:
    ClientOptions options_;
    std::mt19937 rng_;
};

} // namespace httpget
