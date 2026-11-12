#include "httpget/retry.hpp"

#include <curl/curl.h>
#include <gtest/gtest.h>

TEST(Retry, BackoffDoublesUntilTheCap) {
    httpget::RetryPolicy policy;
    policy.initial_backoff = std::chrono::milliseconds(100);
    policy.max_backoff = std::chrono::milliseconds(1000);
    policy.multiplier = 2.0;
    EXPECT_EQ(httpget::backoff_delay(policy, 1).count(), 100);
    EXPECT_EQ(httpget::backoff_delay(policy, 2).count(), 200);
    EXPECT_EQ(httpget::backoff_delay(policy, 3).count(), 400);
    EXPECT_EQ(httpget::backoff_delay(policy, 4).count(), 800);
    EXPECT_EQ(httpget::backoff_delay(policy, 5).count(), 1000);
    EXPECT_EQ(httpget::backoff_delay(policy, 12).count(), 1000);
}

TEST(Retry, StatusAndTransportSelection) {
    EXPECT_TRUE(httpget::is_retryable_status(503));
    EXPECT_TRUE(httpget::is_retryable_status(429));
    EXPECT_FALSE(httpget::is_retryable_status(404));
    EXPECT_FALSE(httpget::is_retryable_status(200));
    EXPECT_TRUE(httpget::is_retryable_transport(CURLE_OPERATION_TIMEDOUT));
    EXPECT_TRUE(httpget::is_retryable_transport(CURLE_COULDNT_CONNECT));
    EXPECT_FALSE(httpget::is_retryable_transport(CURLE_URL_MALFORMAT));
    EXPECT_TRUE(httpget::method_is_retryable("GET", false));
    EXPECT_FALSE(httpget::method_is_retryable("POST", false));
    EXPECT_TRUE(httpget::method_is_retryable("POST", true));
}

TEST(Retry, ParsesDeltaSecondsAndIgnoresDates) {
    const auto seconds = httpget::parse_retry_after({{"retry-after", "2"}});
    ASSERT_TRUE(seconds);
    EXPECT_EQ(seconds->count(), 2000);

    const auto capped = httpget::parse_retry_after({{"Retry-After", "120"}});
    ASSERT_TRUE(capped);
    EXPECT_EQ(capped->count(), 60000);

    EXPECT_FALSE(httpget::parse_retry_after({{"Retry-After", "Wed, 21 Oct 2015 07:28:00 GMT"}}));
    EXPECT_FALSE(httpget::parse_retry_after({{"Server", "example"}}));
}
