#include "httpget/options.hpp"

#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv, argv + argc);
    return httpget::run(args, std::cout, std::cerr);
}
