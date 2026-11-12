#pragma once

#include "httpget/types.hpp"

#include <string>
#include <vector>

namespace httpget {

[[nodiscard]] std::string format_table(const std::vector<Response>& results);
[[nodiscard]] std::string format_status_line(const Response& result);
[[nodiscard]] std::string format_json(const std::vector<Response>& results, bool include_body);

} // namespace httpget
