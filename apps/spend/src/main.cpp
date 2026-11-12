#include "spend/commands.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    try {
        spend::Environment environment;
        if (const char* database = std::getenv("SPEND_DB");
            database != nullptr && database[0] != '\0') {
            environment.database = database;
        }
        const std::vector<std::string> args(argv, argv + argc);
        return spend::run(args, environment, std::cout, std::cerr);
    } catch (const std::exception& error) {
        std::cerr << "spend: " << error.what() << "\n";
        return 1;
    }
}
