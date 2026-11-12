#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "httpget/options.hpp"

#include "httpget/text.hpp"

#include <CLI/CLI.hpp>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace httpget {
namespace {

bool known_method(std::string_view method) {
    return method == "GET" || method == "HEAD" || method == "POST" || method == "PUT" ||
           method == "PATCH" || method == "DELETE" || method == "OPTIONS";
}

std::optional<Header> parse_header(std::string_view raw) {
    if (raw.find('\r') != std::string_view::npos || raw.find('\n') != std::string_view::npos) {
        return std::nullopt;
    }
    const auto colon = raw.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return std::nullopt;
    }
    const auto name = trim(raw.substr(0, colon));
    const auto value = trim(raw.substr(colon + 1));
    if (name.empty() || name.find(' ') != std::string_view::npos ||
        name.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    return Header{std::string(name), std::string(value)};
}

bool stdin_is_terminal() {
    return ::isatty(STDIN_FILENO) == 1;
}

ParseOutcome fail(std::ostream& err, std::string_view message) {
    err << "httpget: " << message << "\n";
    return ParseOutcome{std::nullopt, 2};
}

} // namespace

std::vector<std::string> read_url_list(std::istream& input) {
    std::vector<std::string> urls;
    std::string line;
    while (std::getline(input, line)) {
        const auto trimmed = trim(line);
        if (trimmed.empty() || trimmed.starts_with('#')) {
            continue;
        }
        urls.emplace_back(trimmed);
    }
    return urls;
}

ParseOutcome parse_args(const std::vector<std::string>& args, std::ostream& out,
                        std::ostream& err) {
    CLI::App app{"httpget fetches one or more URLs concurrently"};
    app.set_version_flag("-V,--version", std::string("httpget ") + HTTPGET_VERSION);
    app.footer(
        "Examples:\n"
        "  httpget https://example.com\n"
        "  httpget --json --retry 2 --jobs 8 https://example.com https://example.org\n"
        "  httpget --output-dir ./pages --url-file urls.txt\n"
        "Retries apply to transport failures and to 408, 425, 429, 500, 502, 503, and 504.\n"
        "GET and HEAD are retried unless you pass --retry 0. Other methods need --retry-all.\n"
        "libcurl proxy environment variables are honored.");

    int jobs = 8;
    int retries = 0;
    int timeout_seconds = 30;
    int connect_seconds = 10;
    int redirects = 10;
    int backoff_ms = 200;
    int max_backoff_ms = 5000;
    std::int64_t max_size = 32 * 1024 * 1024;
    bool json = false;
    bool include_body = false;
    bool fail_on_http = false;
    bool quiet = false;
    bool retry_all = false;
    std::string method;
    std::string data;
    std::string output;
    std::string output_dir;
    std::string url_file;
    std::string user_agent;
    std::vector<std::string> headers;
    std::vector<std::string> urls;

    app.add_option("-j,--jobs", jobs, "Maximum in-flight requests")
        ->default_val(8)
        ->check(CLI::Range(1, 64));
    app.add_option("--retry", retries, "Extra attempts after the first")
        ->default_val(0)
        ->check(CLI::Range(0, 10));
    app.add_flag("--retry-all", retry_all, "Also retry POST, PUT, PATCH, and DELETE");
    app.add_option("--timeout", timeout_seconds, "Total timeout per attempt, in seconds")
        ->default_val(30)
        ->check(CLI::Range(1, 300));
    app.add_option("--connect-timeout", connect_seconds, "Connect timeout per attempt, in seconds")
        ->default_val(10)
        ->check(CLI::Range(1, 300));
    app.add_option("--max-redirects", redirects, "Redirects to follow")
        ->default_val(10)
        ->check(CLI::Range(0, 30));
    app.add_option("--backoff-ms", backoff_ms, "Initial retry backoff in milliseconds")
        ->default_val(200)
        ->check(CLI::Range(0, 60000));
    app.add_option("--max-backoff-ms", max_backoff_ms, "Maximum retry backoff in milliseconds")
        ->default_val(5000)
        ->check(CLI::Range(0, 60000));
    app.add_option("--max-size", max_size, "Maximum accepted response size, in bytes")
        ->default_val(max_size)
        ->check(CLI::Range(std::int64_t{1}, std::int64_t{1024LL * 1024LL * 1024LL}));
    app.add_flag("--json", json, "Print a JSON array of results");
    app.add_flag("--include-body", include_body, "Include response bodies in JSON output");
    app.add_flag("--fail", fail_on_http, "Exit 1 when an HTTP status is 400 or higher");
    app.add_flag("-q,--quiet", quiet, "Suppress the human-readable summary");
    app.add_option("-X,--method", method,
                   "HTTP method. Defaults to GET, or POST when --data is set");
    app.add_option("-d,--data", data, "Request body");
    app.add_option("-H,--header", headers, "Request header, 'Name: value'");
    app.add_option("-o,--output", output, "Write one response body to this file");
    app.add_option("--output-dir", output_dir,
                   "Write response bodies to numbered files in this directory");
    app.add_option("--url-file", url_file, "Read additional URLs from a file");
    app.add_option("-A,--user-agent", user_agent, "Override the User-Agent");
    app.add_option("urls", urls, "URLs to fetch. A single '-' reads URLs from stdin");

    try {
        // CLI11 pops arguments from the back, matching parse(argc, argv). Copy with
        // indexes: assigning from reverse iterators trips -Wnull-dereference on GCC -O3.
        std::vector<std::string> cli_args;
        if (args.size() > 1) {
            cli_args.reserve(args.size() - 1);
            for (std::size_t index = args.size(); index-- > 1;) {
                cli_args.push_back(args[index]);
            }
        }
        app.parse(cli_args);
    } catch (const CLI::ParseError& error) {
        const int code = app.exit(error, out, err);
        return ParseOutcome{std::nullopt, code == 0 ? 0 : 2};
    }

    if (connect_seconds > timeout_seconds) {
        return fail(err, "connect timeout cannot exceed the request timeout");
    }
    if (max_backoff_ms < backoff_ms) {
        return fail(err, "max backoff cannot be smaller than the initial backoff");
    }
    if (include_body && !json) {
        return fail(err, "--include-body requires --json");
    }
    if (!output.empty() && !output_dir.empty()) {
        return fail(err, "use either --output or --output-dir");
    }

    std::vector<std::string> expanded;
    bool read_stdin = false;
    for (const auto& url : urls) {
        if (url == "-") {
            if (read_stdin) {
                return fail(err, "stdin can only be read once");
            }
            if (stdin_is_terminal()) {
                return fail(
                    err, "refusing to read URLs from a terminal; pass --url-file or pipe them in");
            }
            auto from_stdin = read_url_list(std::cin);
            expanded.insert(expanded.end(), from_stdin.begin(), from_stdin.end());
            read_stdin = true;
        } else {
            expanded.push_back(url);
        }
    }
    if (!url_file.empty()) {
        std::ifstream file(url_file);
        if (!file) {
            return fail(err, "cannot read URL file " + url_file);
        }
        auto from_file = read_url_list(file);
        expanded.insert(expanded.end(), from_file.begin(), from_file.end());
    }
    if (expanded.empty()) {
        return fail(err, "no URLs to fetch");
    }
    if (!output.empty() && expanded.size() != 1) {
        return fail(err, "--output requires exactly one URL");
    }

    const auto verb =
        method.empty() ? std::string(data.empty() ? "GET" : "POST") : upper_copy(method);
    if (!known_method(verb)) {
        return fail(err, "unsupported method " + verb);
    }

    std::vector<Header> parsed_headers;
    parsed_headers.reserve(headers.size());
    for (const auto& header : headers) {
        auto parsed = parse_header(header);
        if (!parsed) {
            return fail(err, "invalid header '" + header + "' (expected 'Name: value')");
        }
        parsed_headers.push_back(std::move(*parsed));
    }

    RunOptions options;
    options.json = json;
    options.include_body = include_body;
    options.fail_on_http = fail_on_http;
    options.quiet = quiet;
    if (!output.empty()) {
        options.output_file = output;
    }
    if (!output_dir.empty()) {
        options.output_dir = output_dir;
    }
    options.client.max_in_flight = jobs;
    options.client.timeout = std::chrono::seconds(timeout_seconds);
    options.client.connect_timeout = std::chrono::seconds(connect_seconds);
    options.client.max_redirects = redirects;
    options.client.max_response_bytes = static_cast<std::size_t>(max_size);
    options.client.user_agent = user_agent;
    options.client.retry.max_attempts = retries + 1;
    options.client.retry.initial_backoff = std::chrono::milliseconds(backoff_ms);
    options.client.retry.max_backoff = std::chrono::milliseconds(max_backoff_ms);
    options.client.retry.retry_non_idempotent = retry_all;
    options.requests.reserve(expanded.size());
    for (auto& url : expanded) {
        Request request;
        request.url = std::move(url);
        request.method = verb;
        request.headers = parsed_headers;
        request.body = data;
        options.requests.push_back(std::move(request));
    }
    return ParseOutcome{std::move(options), 0};
}

} // namespace httpget
