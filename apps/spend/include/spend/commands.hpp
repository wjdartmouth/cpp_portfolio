#pragma once

#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace spend {

struct Environment {
    std::optional<std::string> database;
};

[[nodiscard]] int run(const std::vector<std::string>& args, const Environment& environment,
                      std::ostream& out, std::ostream& err);

} // namespace spend
