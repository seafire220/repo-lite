// A very small test harness: TEST(name) { CHECK(...); } and a main that runs them all.
#pragma once

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace check {

struct Test {
    const char* name;
    void (*run)();
};

inline std::vector<Test>& all() {
    static std::vector<Test> tests;
    return tests;
}

inline int& failures() {
    static int count = 0;
    return count;
}

struct Register {
    Register(const char* name, void (*run)()) { all().push_back({name, run}); }
};

// Where the shared files are (the main project's copy in shared/).
inline std::string shared(const std::string& path) { return std::string(LITE_SHARED) + "/" + path; }
// Where Lite's test character and its recordings of Standard are (fixtures/).
inline std::string fixture(const std::string& path) { return std::string(LITE_FIXTURES) + "/" + path; }

// A folder of the system's temporary files for a test's own (its name, and this run's process number, so tests of
// two builds running at once never share one).
std::string scratch(const std::string& name);

}  // namespace check

#define TEST(name)                                                  \
    static void name();                                             \
    static ::check::Register register_##name(#name, name);          \
    static void name()

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::fprintf(stderr, "  %s:%d: failed: %s\n", __FILE__, __LINE__, #cond);       \
            ++::check::failures();                                                          \
        }                                                                                   \
    } while (0)

// CHECK, and leave the test when it fails (for what the rest of the test needs).
#define REQUIRE(cond)                                                                       \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::fprintf(stderr, "  %s:%d: failed: %s\n", __FILE__, __LINE__, #cond);       \
            ++::check::failures();                                                          \
            return;                                                                         \
        }                                                                                   \
    } while (0)

#define CHECK_NEAR(a, b, tolerance)                                                                         \
    do {                                                                                                    \
        double check_a = (a), check_b = (b);                                                                \
        if (!(std::fabs(check_a - check_b) <= (tolerance))) {                                              \
            std::fprintf(stderr, "  %s:%d: failed: %s = %g, %s = %g (tolerance %g)\n", __FILE__, __LINE__, #a, \
                         check_a, #b, check_b, static_cast<double>(tolerance));                             \
            ++::check::failures();                                                                          \
        }                                                                                                   \
    } while (0)
