#include "httpget/format.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <string>

TEST(Format, JsonOmitsTheBodyUnlessAsked) {
    httpget::Response response;
    response.url = "https://example.com";
    response.final_url = "https://example.com/";
    response.method = "GET";
    response.status = 200;
    response.bytes = 5;
    response.body = "hello";
    response.elapsed = std::chrono::milliseconds(12);
    response.attempts = 1;

    const auto summary = nlohmann::json::parse(httpget::format_json({response}, false));
    ASSERT_EQ(summary.size(), 1);
    EXPECT_EQ(summary[0].at("status"), 200);
    EXPECT_EQ(summary[0].at("bytes"), 5);
    EXPECT_EQ(summary[0].at("error"), nullptr);
    EXPECT_FALSE(summary[0].contains("body"));

    const auto full = nlohmann::json::parse(httpget::format_json({response}, true));
    EXPECT_EQ(full[0].at("body"), "hello");
}

TEST(Format, BinaryBodiesAreBase64) {
    httpget::Response response;
    response.url = "https://example.com/bin";
    response.final_url = response.url;
    response.method = "GET";
    response.status = 200;
    response.body = std::string("\xff", 1);
    response.bytes = 1;
    const auto json = nlohmann::json::parse(httpget::format_json({response}, true));
    EXPECT_EQ(json[0].at("body"), nullptr);
    EXPECT_EQ(json[0].at("body_base64"), "_w");
}

TEST(Format, TableShowsTransportErrors) {
    httpget::Response response;
    response.url = "https://down.example";
    response.method = "GET";
    response.error = "connection refused";
    response.attempts = 3;
    response.elapsed = std::chrono::milliseconds(40);
    const auto table = httpget::format_table({response});
    EXPECT_NE(table.find("ERR"), std::string::npos);
    EXPECT_NE(table.find("connection refused"), std::string::npos);
    EXPECT_NE(table.find("https://down.example"), std::string::npos);
    EXPECT_NE(httpget::format_status_line(response).find("connection refused"), std::string::npos);
}
