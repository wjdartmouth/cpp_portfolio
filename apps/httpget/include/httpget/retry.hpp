#pragma once

#include "httpget/types.hpp"

#include <chrono>
#include <optional>
#include <string_view>

namespace httpget {

struct RetryPolicy {
    // Total attempts, including the first one. 1 means no retries.
    int max_attempts = 1;
    std::chrono::milliseconds initial_backoff{200};
    std::chrono::milliseconds max_backoff{5000};
    double multiplier = 2.0;
    // GET and HEAD are retried unless this is set, which also retries POST and friends.
    bool retry_non_idempotent = false;
};

[[nodiscard]] bool method_is_retryable(std::string_view method, bool retry_non_idempotent);
[[nodiscard]] bool is_retryable_status(int status);
[[nodiscard]] bool is_retryable_transport(int curl_code);

// `failed_attempt` is 1 for the first failure. The delay doubles until max_backoff.
[[nodiscard]] std::chrono::milliseconds backoff_delay(const RetryPolicy& policy,
                                                      int failed_attempt);

// Parses a delta-seconds Retry-After header. HTTP-date values are ignored.
// The result is capped at 60 seconds.
[[nodiscard]] std::optional<std::chrono::milliseconds>
parse_retry_after(const std::vector<Header>& headers);

} // namespace httpget
