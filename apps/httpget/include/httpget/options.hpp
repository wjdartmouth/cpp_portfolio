#pragma once

#include "httpget/client.hpp"

#include <filesystem>
#include <iosfwd>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace httpget {

struct RunOptions {
    std::vector<Request> requests;
    ClientOptions client;
    bool json = false;
    bool include_body = false;
    bool fail_on_http = false;
    bool quiet = false;
    std::optional<std::filesystem::path> output_file;
    std::optional<std::filesystem::path> output_dir;
};

struct ParseOutcome {
    std::optional<RunOptions> options;
    int exit_code = 0;
};

[[nodiscard]] std::vector<std::string> read_url_list(std::istream& input);

[[nodiscard]] ParseOutcome parse_args(const std::vector<std::string>& args, std::ostream& out,
                                      std::ostream& err);

[[nodiscard]] int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

} // namespace httpget
