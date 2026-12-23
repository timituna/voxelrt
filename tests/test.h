// A very small test harness: no library to adopt (design 11.2), good enough for CTest.
#pragma once

#include <cstdlib>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace vxtest {

struct TestCase {
    const char* name; // "group.what_is_checked"
    void (*run)();
};
std::vector<TestCase>& registry();

struct Registrar {
    Registrar(const char* name, void (*run)()) { registry().push_back({name, run}); }
};

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Skipped : std::runtime_error { // e.g. no Vulkan device on this machine
    using std::runtime_error::runtime_error;
};

[[noreturn]] inline void failAt(const char* file, int line, const std::string& what) {
    throw Failure(std::format("{}:{}: {}", file, line, what));
}

template <class Exception, class F> bool throws(F&& f) {
    try {
        f();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

inline bool environmentFlag(const char* name) {
    const char* value = std::getenv(name);
    return value && *value && *value != '0';
}

} // namespace vxtest

#define VX_CONCAT2(a, b) a##b
#define VX_CONCAT(a, b) VX_CONCAT2(a, b)
#define VX_TEST(name)                                                                                      \
    static void VX_CONCAT(vxTest, __LINE__)();                                                             \
    static const vxtest::Registrar VX_CONCAT(vxRegistrar, __LINE__)(name, &VX_CONCAT(vxTest, __LINE__));   \
    static void VX_CONCAT(vxTest, __LINE__)()

#define CHECK(condition)                                                                                   \
    do {                                                                                                   \
        if (!(condition)) vxtest::failAt(__FILE__, __LINE__, "CHECK(" #condition ")");                     \
    } while (false)

#define CHECK_MSG(condition, ...)                                                                          \
    do {                                                                                                   \
        if (!(condition))                                                                                  \
            vxtest::failAt(__FILE__, __LINE__, "CHECK(" #condition "): " + std::format(__VA_ARGS__));      \
    } while (false)
