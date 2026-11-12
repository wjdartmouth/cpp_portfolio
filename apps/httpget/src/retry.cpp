#include "httpget/retry.hpp"

#include "httpget/text.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <curl/curl.h>

namespace httpget {

bool method_is_retryable(std::string_view method, bool retry_non_idempotent) {
    if (retry_non_idempotent) {
        return true;
    }
    return method == "GET" || method == "HEAD";
}

bool is_retryable_status(int status) {
    switch (status) {
        case 408:
        case 425:
        case 429:
        case 500:
        case 502:
        case 503:
        case 504:
            return true;
        default:
            return false;
    }
}

bool is_retryable_transport(int code) {
    switch (static_cast<CURLcode>(code)) {
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_CONNECT:
        case CURLE_OPERATION_TIMEDOUT:
        case CURLE_RECV_ERROR:
        case CURLE_SEND_ERROR:
        case CURLE_GOT_NOTHING:
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PARTIAL_FILE:
        case CURLE_WEIRD_SERVER_REPLY:
            return true;
        default:
            return false;
    }
}

std::chrono::milliseconds backoff_delay(const RetryPolicy& policy, int failed_attempt) {
    if (policy.initial_backoff.count() <= 0) {
        return std::chrono::milliseconds(0);
    }
    if (failed_attempt < 1) {
        failed_attempt = 1;
    }
    double delay = static_cast<double>(policy.initial_backoff.count());
    const double cap = static_cast<double>(std::max<std::int64_t>(policy.max_backoff.count(), 0));
    for (int i = 1; i < failed_attempt; ++i) {
        delay *= policy.multiplier;
        if (delay >= cap) {
            return policy.max_backoff;
        }
    }
    if (delay >= cap) {
        return policy.max_backoff;
    }
    if (delay < 0) {
        return std::chrono::milliseconds(0);
    }
    return std::chrono::milliseconds(static_cast<std::int64_t>(delay));
}

std::optional<std::chrono::milliseconds> parse_retry_after(const std::vector<Header>& headers) {
    for (const auto& header : headers) {
        if (!iequals(header.name, "Retry-After")) {
            continue;
        }
        const auto value = trim(header.value);
        int seconds = 0;
        const auto result = std::from_chars(value.data(), value.data() + value.size(), seconds);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || seconds < 0) {
            return std::nullopt;
        }
        if (seconds > 60) {
            seconds = 60;
        }
        return std::chrono::seconds(seconds);
    }
    return std::nullopt;
}

} // namespace httpget
