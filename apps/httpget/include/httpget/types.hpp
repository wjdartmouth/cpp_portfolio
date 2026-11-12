#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace httpget {

struct Header {
    std::string name;
    std::string value;
};

struct Request {
    std::string url;
    std::string method = "GET";
    std::vector<Header> headers;
    std::string body;
};

struct Response {
    std::string url;
    std::string final_url;
    std::string method;
    int status = 0;
    std::string body;
    std::size_t bytes = 0;
    std::vector<Header> headers;
    std::chrono::milliseconds elapsed{0};
    int attempts = 0;
    std::string error;
    std::optional<std::filesystem::path> saved_to;
};

} // namespace httpget
