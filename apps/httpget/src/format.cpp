#include "httpget/format.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <nlohmann/json.hpp>
#include <string_view>

namespace httpget {
namespace {

bool is_utf8(std::string_view text) {
    const auto* cursor = reinterpret_cast<const unsigned char*>(text.data());
    const auto* end = cursor + text.size();
    while (cursor < end) {
        if (*cursor <= 0x7F) {
            ++cursor;
            continue;
        }
        int extra = 0;
        if ((*cursor & 0xE0) == 0xC0) {
            extra = 1;
            if (*cursor < 0xC2) {
                return false;
            }
        } else if ((*cursor & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((*cursor & 0xF8) == 0xF0) {
            extra = 3;
            if (*cursor > 0xF4) {
                return false;
            }
        } else {
            return false;
        }
        if (end - cursor < extra + 1) {
            return false;
        }
        for (int i = 1; i <= extra; ++i) {
            if ((cursor[i] & 0xC0) != 0x80) {
                return false;
            }
        }
        cursor += static_cast<std::ptrdiff_t>(extra) + 1;
    }
    return true;
}

std::string base64_encode(std::string_view input) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((input.size() + 2) / 3 * 4);
    std::uint32_t bits = 0;
    int count = 0;
    for (unsigned char byte : input) {
        bits = (bits << 8) | byte;
        count += 8;
        while (count >= 6) {
            count -= 6;
            out.push_back(kAlphabet[(bits >> count) & 0x3F]);
        }
    }
    if (count > 0) {
        out.push_back(kAlphabet[(bits << (6 - count)) & 0x3F]);
    }
    return out;
}

std::string utf8_or_escaped(std::string_view text) {
    if (is_utf8(text)) {
        return std::string(text);
    }
    std::string out;
    for (unsigned char c : text) {
        if (c >= 32 && c < 127) {
            out.push_back(static_cast<char>(c));
        } else {
            out += std::format("\\x{:02x}", c);
        }
    }
    return out;
}

std::string format_elapsed(std::chrono::milliseconds elapsed) {
    if (elapsed.count() < 1000) {
        return std::format("{} ms", elapsed.count());
    }
    return std::format("{:.2f} s", static_cast<double>(elapsed.count()) / 1000.0);
}

} // namespace

std::string format_status_line(const Response& result) {
    if (!result.error.empty()) {
        return std::format("error: {} ({} attempts, {})", result.error, result.attempts,
                           format_elapsed(result.elapsed));
    }
    return std::format("{} {} bytes in {} ({} attempts)", result.status, result.bytes,
                       format_elapsed(result.elapsed), result.attempts);
}

std::string format_table(const std::vector<Response>& results) {
    std::string out = "idx  status  bytes     time      tries  url\n";
    int index = 1;
    for (const auto& result : results) {
        const auto status = result.error.empty() ? std::to_string(result.status) : "ERR";
        out += std::format("{:>3}  {:>6}  {:>8}  {:>8}  {:>5}  {}", index, status, result.bytes,
                           format_elapsed(result.elapsed), result.attempts, result.url);
        if (!result.error.empty()) {
            out += "  ";
            out += result.error;
        }
        out.push_back('\n');
        ++index;
    }
    return out;
}

std::string format_json(const std::vector<Response>& results, bool include_body) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto& result : results) {
        nlohmann::json item = {
            {"url", utf8_or_escaped(result.url)},
            {"final_url", utf8_or_escaped(result.final_url)},
            {"method", result.method},
            {"status", result.status},
            {"bytes", result.bytes},
            {"elapsed_ms", result.elapsed.count()},
            {"attempts", result.attempts},
            {"error", result.error.empty() ? nlohmann::json(nullptr)
                                           : nlohmann::json(utf8_or_escaped(result.error))},
            {"saved_to", result.saved_to ? nlohmann::json(result.saved_to->string())
                                         : nlohmann::json(nullptr)}};
        if (include_body) {
            if (is_utf8(result.body)) {
                item["body"] = result.body;
            } else {
                item["body"] = nullptr;
                item["body_base64"] = base64_encode(result.body);
            }
        }
        array.push_back(std::move(item));
    }
    return array.dump(2);
}

} // namespace httpget
