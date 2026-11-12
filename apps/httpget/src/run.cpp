#include "httpget/client.hpp"
#include "httpget/format.hpp"
#include "httpget/options.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace httpget {
namespace {

void write_file(const std::filesystem::path& path, std::string_view body) {
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    const auto temporary = std::filesystem::path(path.string() + ".tmp");
    {
        std::ofstream output(temporary, std::ios::binary);
        if (!output) {
            throw std::runtime_error("cannot open " + temporary.string());
        }
        output.write(body.data(), static_cast<std::streamsize>(body.size()));
        if (!output) {
            throw std::runtime_error("cannot write " + temporary.string());
        }
    }
    std::filesystem::rename(temporary, path);
}

} // namespace

int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    try {
        auto parsed = parse_args(args, out, err);
        if (!parsed.options) {
            return parsed.exit_code;
        }
        auto options = std::move(*parsed.options);
        const bool save = options.output_file.has_value() || options.output_dir.has_value();
        const bool print_body = options.requests.size() == 1 && !options.json && !save;
        options.client.keep_bodies = options.include_body || save || print_body;

        Client client(options.client);
        auto results = client.execute(std::move(options.requests));

        if (options.output_file) {
            write_file(*options.output_file, results.at(0).body);
            results[0].saved_to = *options.output_file;
        }
        if (options.output_dir) {
            std::filesystem::create_directories(*options.output_dir);
            for (std::size_t i = 0; i < results.size(); ++i) {
                const auto path = *options.output_dir / std::format("{:03d}.body", i + 1);
                write_file(path, results[i].body);
                results[i].saved_to = path;
            }
        }

        if (options.json) {
            out << format_json(results, options.include_body) << '\n';
        } else if (print_body) {
            out << results.front().body;
            if (!options.quiet) {
                err << format_status_line(results.front()) << '\n';
            }
        } else if (!options.quiet) {
            out << format_table(results);
        }

        for (const auto& result : results) {
            if (!result.error.empty() || result.status == 0) {
                return 1;
            }
            if (options.fail_on_http && result.status >= 400) {
                return 1;
            }
        }
        return 0;
    } catch (const std::exception& error) {
        err << "httpget: " << error.what() << "\n";
        return 1;
    }
}

} // namespace httpget
