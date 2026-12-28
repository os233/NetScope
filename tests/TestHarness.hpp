#pragma once
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace netscope::test {

struct Case {
    std::string name;
    std::function<int()> fn;
};

inline std::map<std::string, std::vector<Case>>& registry() {
    static std::map<std::string, std::vector<Case>> r;
    return r;
}

inline void register_case(const std::string& suite, const std::string& name, std::function<int()> fn) {
    registry()[suite].push_back({name, std::move(fn)});
}

inline int run_suites(const std::vector<std::string>& suites) {
    int failed = 0, passed = 0;
    for (const auto& s : suites) {
        auto it = registry().find(s);
        if (it == registry().end()) {
            std::cerr << "unknown test suite: " << s << "\n";
            return 2;
        }
        for (const auto& c : it->second) {
            std::cout << "  [RUN] " << s << "." << c.name << "\n" << std::flush;
            int rc = c.fn();
            if (rc == 0) { ++passed; std::cout << "  [PASS] " << s << "." << c.name << "\n" << std::flush; }
            else { ++failed; std::cout << "  [FAIL] " << s << "." << c.name << " (rc=" << rc << ")\n" << std::flush; }
        }
    }
    std::cout << "Tests: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace netscope::test

#define NS_TEST(suite, name) \
    static int suite##_##name(); \
    namespace { struct suite##_##name##_Reg { \
        suite##_##name##_Reg() { netscope::test::register_case(#suite, #name, &suite##_##name); } \
    }; static suite##_##name##_Reg suite##_##name##_reg; } \
    static int suite##_##name()

#define CHECK(cond) do { \
    if (!(cond)) { std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; return 1; } \
} while (0)

#define CHECK_EQ(a, b) do { \
    if (!((a) == (b))) { std::cerr << "CHECK_EQ failed at " << __FILE__ << ":" << __LINE__ \
        << ": " #a " == " #b "\n"; return 1; } \
} while (0)
