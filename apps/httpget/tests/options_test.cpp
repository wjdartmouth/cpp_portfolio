#include "httpget/options.hpp"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>

TEST(ReadUrlList, SkipsBlanksAndComments) {
    std::istringstream input("https://example.com\n\n  # comment\nhttps://example.org/a\n");
    const auto urls = httpget::read_url_list(input);
    ASSERT_EQ(urls.size(), 2u);
    EXPECT_EQ(urls[0], "https://example.com");
    EXPECT_EQ(urls[1], "https://example.org/a");
}

TEST(ParseArgs, DefaultsAndDataMethod) {
    std::ostringstream out;
    std::ostringstream err;
    auto parsed = httpget::parse_args(
        {"httpget", "--data", "{\"a\":1}", "https://example.com/post"}, out, err);
    EXPECT_EQ(parsed.exit_code, 0);
    ASSERT_TRUE(parsed.options);
    ASSERT_EQ(parsed.options->requests.size(), 1u);
    EXPECT_EQ(parsed.options->requests[0].method, "POST");
    EXPECT_EQ(parsed.options->requests[0].body, "{\"a\":1}");
    EXPECT_EQ(parsed.options->client.max_in_flight, 8);
    EXPECT_EQ(parsed.options->client.retry.max_attempts, 1);
}

TEST(ParseArgs, ExplicitMethodHeadersAndRetries) {
    std::ostringstream out;
    std::ostringstream err;
    auto parsed = httpget::parse_args({"httpget", "-X", "put", "--data", "abc", "-H",
                                       "Content-Type: text/plain", "--retry", "2", "--retry-all",
                                       "--jobs", "3", "https://example.com"},
                                      out, err);
    EXPECT_EQ(parsed.exit_code, 0);
    ASSERT_TRUE(parsed.options);
    EXPECT_EQ(parsed.options->requests[0].method, "PUT");
    ASSERT_EQ(parsed.options->requests[0].headers.size(), 1u);
    EXPECT_EQ(parsed.options->requests[0].headers[0].name, "Content-Type");
    EXPECT_EQ(parsed.options->requests[0].headers[0].value, "text/plain");
    EXPECT_EQ(parsed.options->client.retry.max_attempts, 3);
    EXPECT_TRUE(parsed.options->client.retry.retry_non_idempotent);
    EXPECT_EQ(parsed.options->client.max_in_flight, 3);
}

TEST(ParseArgs, RejectsInconsistentFlags) {
    std::ostringstream out;
    std::ostringstream err;
    EXPECT_EQ(httpget::parse_args({"httpget"}, out, err).exit_code, 2);
    EXPECT_EQ(
        httpget::parse_args({"httpget", "--jobs", "0", "https://example.com"}, out, err).exit_code,
        2);
    EXPECT_EQ(httpget::parse_args({"httpget", "--include-body", "https://example.com"}, out, err)
                  .exit_code,
              2);
    EXPECT_EQ(httpget::parse_args({"httpget", "-o", "out.bin", "https://a", "https://b"}, out, err)
                  .exit_code,
              2);
    EXPECT_EQ(
        httpget::parse_args({"httpget", "-H", "not a header", "https://example.com"}, out, err)
            .exit_code,
        2);
    EXPECT_EQ(httpget::parse_args(
                  {"httpget", "--connect-timeout", "20", "--timeout", "5", "https://example.com"},
                  out, err)
                  .exit_code,
              2);

    out.str("");
    out.clear();
    err.str("");
    err.clear();
    EXPECT_EQ(httpget::parse_args({"httpget", "--help"}, out, err).exit_code, 0);
    EXPECT_NE(out.str() + err.str(), "");
}

TEST(ParseArgs, ReadsAUrlFile) {
    const auto path = std::filesystem::temp_directory_path() / "httpget-urls.txt";
    {
        std::ofstream file(path);
        file << "# comment\nhttps://example.com/one\n\nhttps://example.com/two\n";
    }
    std::ostringstream out;
    std::ostringstream err;
    auto parsed = httpget::parse_args({"httpget", "--url-file", path.string(), "--json"}, out, err);
    std::filesystem::remove(path);
    EXPECT_EQ(parsed.exit_code, 0);
    ASSERT_TRUE(parsed.options);
    ASSERT_EQ(parsed.options->requests.size(), 2u);
    EXPECT_EQ(parsed.options->requests[1].url, "https://example.com/two");
    EXPECT_TRUE(parsed.options->json);
}
