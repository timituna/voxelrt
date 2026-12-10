#pragma once
// Minimal test harness: VX_TEST registers a function, EXPECT records failures.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace vxtest {

struct Case {
    const char* name;
    std::function<void()> fn;
};
inline std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
inline int& failures() {
    static int count = 0;
    return count;
}
struct Register {
    Register(const char* name, std::function<void()> fn) { cases().push_back({name, std::move(fn)}); }
};

inline int runAll() {
    for (const Case& c : cases()) {
        const int before = failures();
        c.fn();
        std::printf("%s %s\n", failures() == before ? "PASS" : "FAIL", c.name);
    }
    std::printf("%zu tests, %d failed checks\n", cases().size(), failures());
    return failures() == 0 ? 0 : 1;
}

}  // namespace vxtest

#define VX_CAT2(a, b) a##b
#define VX_CAT(a, b) VX_CAT2(a, b)
#define VX_TEST(name)                                                                   \
    static void name();                                                                 \
    static vxtest::Register VX_CAT(reg_, name){#name, name};                            \
    static void name()
#define EXPECT(cond)                                                                    \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            std::fprintf(stderr, "  %s:%d: EXPECT(%s) failed\n", __FILE__, __LINE__, #cond); \
            ++vxtest::failures();                                                       \
        }                                                                               \
    } while (0)
