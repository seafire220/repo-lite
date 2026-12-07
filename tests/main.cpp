#include <cstring>
#include <filesystem>
#include <unistd.h>

#include "check.hpp"

std::string check::scratch(const std::string& name) {
    return (std::filesystem::temp_directory_path() / (name + "-" + std::to_string(::getpid()))).string();
}

// Runs every test, or those whose names contain the first argument.
int main(int argc, char** argv) {
    int ran = 0;
    for (const auto& test : check::all()) {
        if (argc > 1 && !std::strstr(test.name, argv[1])) continue;
        int before = check::failures();
        test.run();
        std::printf("%s %s\n", check::failures() == before ? "ok  " : "FAIL", test.name);
        ++ran;
    }
    std::printf("%d tests, %d failed checks\n", ran, check::failures());
    return check::failures() == 0 && ran > 0 ? 0 : 1;
}
