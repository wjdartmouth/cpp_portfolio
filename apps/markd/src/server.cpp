#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "markd/server.hpp"

#include <CLI/CLI.hpp>
#include <cctype>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <pthread.h>
#include <random>
#include <spdlog/spdlog.h>
#include <string_view>
#include <thread>
#include <utility>

namespace markd {
namespace {

thread_local std::string request_id;
thread_local std::chrono::steady_clock::time_point request_started{};

std::string make_request_id() {
    std::random_device device;
    std::uniform_int_distribution<int> dist(0, 15);
    constexpr char kHex[] = "0123456789abcdef";
    std::string id(16, '0');
    for (char& c : id) {
        c = kHex[dist(device)];
    }
    return id;
}

bool valid_request_id(std::string_view text) {
    if (text.empty() || text.size() > 64) {
        return false;
    }
    for (unsigned char c : text) {
        if (std::isalnum(c) == 0 && c != '-' && c != '_') {
            return false;
        }
    }
    return true;
}

void write_json(httplib::Response& response, int status, const nlohmann::json& body) {
    response.status = status;
    response.set_content(body.dump(), "application/json");
}

void write_error(httplib::Response& response, int status, std::string_view code,
                 std::string_view message) {
    write_json(response, status, nlohmann::json{{"error", {{"code", code}, {"message", message}}}});
}

int status_for(const Error& error) {
    if (error.code == "not_found") {
        return 404;
    }
    if (error.code == "invalid_argument") {
        return 400;
    }
    return 500;
}

void log_access(const httplib::Request& request, const httplib::Response& response) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - request_started);
    const auto id = request_id.empty() ? std::string("-") : request_id;
    spdlog::info("request_id={} method={} path={} status={} elapsed_ms={}", id, request.method,
                 request.path, response.status, elapsed.count());
}

nlohmann::json bookmark_json(const Bookmark& bookmark) {
    return nlohmann::json{{"id", bookmark.id},
                          {"url", bookmark.url},
                          {"title", bookmark.title},
                          {"notes", bookmark.notes},
                          {"tags", bookmark.tags},
                          {"created_at", bookmark.created_at},
                          {"updated_at", bookmark.updated_at}};
}

std::string content_type(const httplib::Request& request) {
    auto value = request.get_header_value("Content-Type");
    const auto semi = value.find(';');
    if (semi != std::string::npos) {
        value.resize(semi);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0) {
        value.erase(value.begin());
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0) {
        value.pop_back();
    }
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

std::optional<nlohmann::json> read_object(const httplib::Request& request,
                                          httplib::Response& response) {
    if (content_type(request) != "application/json") {
        write_error(response, 400, "invalid_argument", "Content-Type must be application/json");
        return std::nullopt;
    }
    if (request.body.empty()) {
        write_error(response, 400, "invalid_argument", "expected a JSON object");
        return std::nullopt;
    }
    try {
        auto json = nlohmann::json::parse(request.body);
        if (!json.is_object()) {
            write_error(response, 400, "invalid_argument", "expected a JSON object");
            return std::nullopt;
        }
        return json;
    } catch (const nlohmann::json::exception&) {
        write_error(response, 400, "invalid_argument", "malformed JSON");
        return std::nullopt;
    }
}

std::optional<std::string> json_string(const nlohmann::json& json, const char* key, bool required,
                                       httplib::Response& response, bool& present) {
    present = json.contains(key);
    if (!present) {
        if (required) {
            write_error(response, 400, "invalid_argument", std::string(key) + " is required");
            return std::nullopt;
        }
        return std::string{};
    }
    if (!json.at(key).is_string()) {
        write_error(response, 400, "invalid_argument", std::string(key) + " must be a string");
        return std::nullopt;
    }
    return json.at(key).get<std::string>();
}

std::optional<std::vector<std::string>> json_tags(const nlohmann::json& json,
                                                  httplib::Response& response, bool& present) {
    present = json.contains("tags");
    if (!present) {
        return std::vector<std::string>{};
    }
    if (!json.at("tags").is_array()) {
        write_error(response, 400, "invalid_argument", "tags must be an array of strings");
        return std::nullopt;
    }
    std::vector<std::string> tags;
    for (const auto& item : json.at("tags")) {
        if (!item.is_string()) {
            write_error(response, 400, "invalid_argument", "tags must be an array of strings");
            return std::nullopt;
        }
        tags.push_back(item.get<std::string>());
    }
    return tags;
}

std::string path_id(const httplib::Request& request) {
    const auto found = request.path_params.find("id");
    if (found == request.path_params.end()) {
        return {};
    }
    return found->second;
}

void fail(httplib::Response& response, const Error& error) {
    const int status = status_for(error);
    if (status == 500) {
        spdlog::error("request_id={} domain error code={} message={}", request_id, error.code,
                      error.message);
        write_error(response, 500, "internal", "internal error");
        return;
    }
    write_error(response, status, error.code, error.message);
}

template <typename Fn> httplib::Server::Handler guarded(Fn fn) {
    return [fn = std::move(fn)](const httplib::Request& request, httplib::Response& response) {
        try {
            fn(request, response);
        } catch (const sqlitepp::Error& error) {
            spdlog::error("request_id={} database error: {}", request_id, error.what());
            write_error(response, 500, "database", "internal database error");
        } catch (const std::exception& error) {
            spdlog::error("request_id={} error: {}", request_id, error.what());
            write_error(response, 500, "internal", "internal error");
        }
        log_access(request, response);
    };
}

bool response_is_json(const httplib::Response& response) {
    if (response.body.empty()) {
        return false;
    }
    const auto type = response.get_header_value("Content-Type");
    return type.find("application/json") != std::string::npos;
}

std::optional<int> parse_port(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    int port = 0;
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, port);
    if (result.ec != std::errc{} || result.ptr != end || port < 1 || port > 65535) {
        return std::nullopt;
    }
    return port;
}

bool valid_host(std::string_view host) {
    if (host.empty() || host.size() > 255) {
        return false;
    }
    return host.find_first_of(" \t\r\n") == std::string_view::npos;
}

void ensure_parent(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
}

} // namespace

ParseOutcome parse_args(const std::vector<std::string>& args, const Environment& environment,
                        std::ostream& out, std::ostream& err) {
    CLI::App app{"markd is a local bookmark service"};
    app.set_version_flag("-V,--version", std::string("markd ") + MARKD_VERSION);
    app.footer("Examples:\n"
               "  markd --db bookmarks.db --port 8080\n"
               "  curl -s localhost:8080/health\n"
               "The default bind address is 127.0.0.1. Put a proxy in front if you need TLS.");

    std::string host_flag;
    std::string port_flag;
    std::string db_flag;
    bool verbose = false;
    app.add_option("--host", host_flag, "Bind address (default: 127.0.0.1)");
    app.add_option("--port", port_flag, "TCP port (default: 8080)");
    app.add_option("--db", db_flag, "SQLite database path (default: bookmarks.db)");
    app.add_flag("--verbose", verbose, "Log at debug level");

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

    Config config;
    config.verbose = verbose;
    if (!host_flag.empty()) {
        config.host = host_flag;
    } else if (environment.host && !environment.host->empty()) {
        config.host = *environment.host;
    }
    if (!valid_host(config.host)) {
        err << "markd: host is invalid\n";
        return ParseOutcome{std::nullopt, 2};
    }

    std::string port_text = port_flag;
    if (port_text.empty() && environment.port) {
        port_text = *environment.port;
    }
    if (!port_text.empty()) {
        auto port = parse_port(port_text);
        if (!port) {
            err << "markd: port must be between 1 and 65535\n";
            return ParseOutcome{std::nullopt, 2};
        }
        config.port = *port;
    }

    if (!db_flag.empty()) {
        config.database = db_flag;
    } else if (environment.database && !environment.database->empty()) {
        config.database = *environment.database;
    }
    return ParseOutcome{std::move(config), 0};
}

void mount(httplib::Server& server, BookmarkStore& store) {
    server.set_pre_routing_handler(
        [](const httplib::Request& request, httplib::Response& response) {
            request_started = std::chrono::steady_clock::now();
            const auto incoming = request.get_header_value("X-Request-Id");
            request_id = valid_request_id(incoming) ? incoming : make_request_id();
            response.set_header("X-Request-Id", request_id);
            return httplib::Server::HandlerResponse::Unhandled;
        });

    server.set_exception_handler(
        [](const httplib::Request&, httplib::Response& response, std::exception_ptr pointer) {
            try {
                if (pointer) {
                    std::rethrow_exception(pointer);
                }
            } catch (const std::exception& error) {
                spdlog::error("request_id={} unhandled exception: {}", request_id, error.what());
            } catch (...) {
                spdlog::error("request_id={} unhandled exception", request_id);
            }
            write_error(response, 500, "internal", "internal error");
        });

    server.set_error_handler([](const httplib::Request& request, httplib::Response& response) {
        if (response_is_json(response)) {
            return;
        }
        const int status = response.status >= 400 ? response.status : 404;
        const char* code = "http_error";
        const char* message = "request failed";
        if (status == 404) {
            code = "not_found";
            message = "not found";
        } else if (status == 413) {
            code = "payload_too_large";
            message = "request body is too large";
        }
        write_error(response, status, code, message);
        log_access(request, response);
    });

    server.Get("/health", guarded([](const httplib::Request&, httplib::Response& response) {
                   write_json(response, 200, nlohmann::json{{"status", "ok"}});
               }));

    server.Get("/ready", guarded([&store](const httplib::Request&, httplib::Response& response) {
                   try {
                       store.ping();
                       write_json(response, 200, nlohmann::json{{"status", "ready"}});
                   } catch (const sqlitepp::Error& error) {
                       spdlog::error("request_id={} readiness check failed: {}", request_id,
                                     error.what());
                       write_error(response, 503, "unavailable", "database is not ready");
                   }
               }));

    server.Post("/v1/bookmarks",
                guarded([&store](const httplib::Request& request, httplib::Response& response) {
                    auto json = read_object(request, response);
                    if (!json) {
                        return;
                    }
                    bool present = false;
                    auto url = json_string(*json, "url", true, response, present);
                    if (!url) {
                        return;
                    }
                    auto title = json_string(*json, "title", true, response, present);
                    if (!title) {
                        return;
                    }
                    auto notes = json_string(*json, "notes", false, response, present);
                    if (!notes) {
                        return;
                    }
                    bool tags_present = false;
                    auto tags = json_tags(*json, response, tags_present);
                    if (!tags) {
                        return;
                    }
                    NewBookmark bookmark;
                    bookmark.url = std::move(*url);
                    bookmark.title = std::move(*title);
                    bookmark.notes = std::move(*notes);
                    bookmark.tags = std::move(*tags);
                    auto created = store.create(bookmark);
                    if (!created) {
                        fail(response, created.error());
                        return;
                    }
                    response.set_header("Location", "/v1/bookmarks/" + created->id);
                    write_json(response, 201, bookmark_json(*created));
                }));

    server.Get("/v1/bookmarks",
               guarded([&store](const httplib::Request& request, httplib::Response& response) {
                   ListQuery query;
                   query.text = request.get_param_value("q");
                   query.tag = request.get_param_value("tag");
                   query.cursor = request.get_param_value("cursor");
                   const auto limit_text = request.get_param_value("limit");
                   if (!limit_text.empty()) {
                       int limit = 0;
                       const auto result = std::from_chars(
                           limit_text.data(), limit_text.data() + limit_text.size(), limit);
                       if (result.ec != std::errc{} ||
                           result.ptr != limit_text.data() + limit_text.size() || limit < 1 ||
                           limit > 100) {
                           write_error(response, 400, "invalid_argument",
                                       "limit must be between 1 and 100");
                           return;
                       }
                       query.limit = limit;
                   }
                   auto page = store.list(query);
                   if (!page) {
                       fail(response, page.error());
                       return;
                   }
                   nlohmann::json body;
                   body["items"] = nlohmann::json::array();
                   for (const auto& item : page->items) {
                       body["items"].push_back(bookmark_json(item));
                   }
                   body["next_cursor"] = page->next_cursor ? nlohmann::json(*page->next_cursor)
                                                           : nlohmann::json(nullptr);
                   write_json(response, 200, body);
               }));

    server.Get("/v1/bookmarks/:id",
               guarded([&store](const httplib::Request& request, httplib::Response& response) {
                   auto bookmark = store.get(path_id(request));
                   if (!bookmark) {
                       fail(response, bookmark.error());
                       return;
                   }
                   write_json(response, 200, bookmark_json(*bookmark));
               }));

    server.Patch("/v1/bookmarks/:id",
                 guarded([&store](const httplib::Request& request, httplib::Response& response) {
                     auto json = read_object(request, response);
                     if (!json) {
                         return;
                     }
                     BookmarkPatch patch;
                     bool present = false;
                     if (json->contains("url")) {
                         auto url = json_string(*json, "url", true, response, present);
                         if (!url) {
                             return;
                         }
                         patch.url = std::move(*url);
                     }
                     if (json->contains("title")) {
                         auto title = json_string(*json, "title", true, response, present);
                         if (!title) {
                             return;
                         }
                         patch.title = std::move(*title);
                     }
                     if (json->contains("notes")) {
                         auto notes = json_string(*json, "notes", true, response, present);
                         if (!notes) {
                             return;
                         }
                         patch.notes = std::move(*notes);
                     }
                     bool tags_present = false;
                     if (json->contains("tags")) {
                         auto tags = json_tags(*json, response, tags_present);
                         if (!tags) {
                             return;
                         }
                         patch.tags = std::move(*tags);
                     }
                     auto updated = store.update(path_id(request), patch);
                     if (!updated) {
                         fail(response, updated.error());
                         return;
                     }
                     write_json(response, 200, bookmark_json(*updated));
                 }));

    server.Delete("/v1/bookmarks/:id",
                  guarded([&store](const httplib::Request& request, httplib::Response& response) {
                      auto removed = store.remove(path_id(request));
                      if (!removed) {
                          fail(response, removed.error());
                          return;
                      }
                      response.status = 204;
                  }));
}

int serve(const Config& config) {
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
    spdlog::set_level(config.verbose ? spdlog::level::debug : spdlog::level::info);

    ensure_parent(config.database);
    auto db = sqlitepp::Database::open(config.database);
    migrate(db);
    BookmarkStore store(db);

    httplib::Server server;
    server.set_payload_max_length(config.max_body_bytes);
    server.set_read_timeout(std::chrono::seconds(10));
    server.set_write_timeout(std::chrono::seconds(10));
    mount(server, store);

    if (!server.bind_to_port(config.host, config.port)) {
        spdlog::error("failed to bind {}:{}", config.host, config.port);
        return 1;
    }
    spdlog::info("listening on http://{}:{} database {}", config.host, config.port,
                 config.database.string());

    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    if (pthread_sigmask(SIG_BLOCK, &signals, nullptr) != 0) {
        spdlog::error("failed to block shutdown signals");
        return 1;
    }

    std::thread worker([&server] { server.listen_after_bind(); });
    int received = 0;
    if (sigwait(&signals, &received) != 0) {
        spdlog::error("sigwait failed");
        server.stop();
        worker.join();
        return 1;
    }
    spdlog::info("received signal {}, shutting down", received);
    server.stop();
    worker.join();
    return 0;
}

} // namespace markd
