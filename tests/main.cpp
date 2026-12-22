// vx_tests [prefix...]: runs every test whose name starts with one of the prefixes (default: all).
// Exit code 77 tells CTest that everything selected was skipped.
#include "test.h"

#include <cstdio>
#include <cstring>

std::vector<vxtest::TestCase>& vxtest::registry() {
    static std::vector<TestCase> tests;
    return tests;
}

int main(int argc, char** argv) {
    int passed = 0, failed = 0, skipped = 0;
    for (const vxtest::TestCase& test : vxtest::registry()) {
        bool selected = argc < 2;
        for (int i = 1; i < argc; ++i) selected |= std::strncmp(test.name, argv[i], std::strlen(argv[i])) == 0;
        if (!selected) continue;
        try {
            test.run();
            ++passed;
            std::printf("ok      %s\n", test.name);
        } catch (const vxtest::Skipped& reason) {
            ++skipped;
            std::printf("skipped %s: %s\n", test.name, reason.what());
        } catch (const std::exception& error) {
            ++failed;
            std::printf("FAILED  %s\n        %s\n", test.name, error.what());
        }
        std::fflush(stdout);
    }
    std::printf("%d passed, %d failed, %d skipped\n", passed, failed, skipped);
    if (failed > 0 || passed + skipped == 0) return 1;
    return passed == 0 ? 77 : 0;
}
