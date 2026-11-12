#pragma once

#include "markd/store.hpp"

#include <filesystem>
#include <httplib.h>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace markd {

struct Environment {
    std::optional<std::string> host;
    std::optional<std::string> port;
    std::optional<std::string> database;
};

struct Config {
    std::string host = "127.0.0.1";
    int port = 8080;
    std::filesystem::path database{"bookmarks.db"};
    std::size_t max_body_bytes = 1024 * 1024;
    bool verbose = false;
};

struct ParseOutcome {
    std::optional<Config> config;
    int exit_code = 0;
};

[[nodiscard]] ParseOutcome parse_args(const std::vector<std::string>& args,
                                      const Environment& environment, std::ostream& out,
                                      std::ostream& err);

void mount(httplib::Server& server, BookmarkStore& store);

// Binds, serves, and returns after SIGINT or SIGTERM.
[[nodiscard]] int serve(const Config& config);

} // namespace markd
