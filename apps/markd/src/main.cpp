#include "markd/server.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    try {
        markd::Environment environment;
        if (const char* host = std::getenv("MARKD_HOST"); host != nullptr && host[0] != '\0') {
            environment.host = host;
        }
        if (const char* port = std::getenv("MARKD_PORT"); port != nullptr && port[0] != '\0') {
            environment.port = port;
        }
        if (const char* database = std::getenv("MARKD_DB");
            database != nullptr && database[0] != '\0') {
            environment.database = database;
        }
        const std::vector<std::string> args(argv, argv + argc);
        const auto parsed = markd::parse_args(args, environment, std::cout, std::cerr);
        if (!parsed.config) {
            return parsed.exit_code;
        }
        return markd::serve(*parsed.config);
    } catch (const std::exception& error) {
        std::cerr << "markd: " << error.what() << "\n";
        return 1;
    }
}
