#include "TestHarness.hpp"
#include <string>
#include <vector>

int main(int argc, char** argv) {
    std::vector<std::string> suites;
    for (int i = 1; i < argc; ++i) suites.emplace_back(argv[i]);
    if (suites.empty()) {
        for (const auto& [name, _] : netscope::test::registry()) suites.push_back(name);
    }
    return netscope::test::run_suites(suites);
}
