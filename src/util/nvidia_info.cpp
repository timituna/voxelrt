#include "util/nvidia_info.h"

#include <fstream>
#include <regex>
#include <sstream>
#include <vector>

namespace util {

std::optional<std::string> nvidiaDriverVersion() {
    std::ifstream in("/proc/driver/nvidia/version");
    if (!in) return std::nullopt;
    std::string line;
    std::getline(in, line);
    static const std::regex re(R"(([0-9]+\.[0-9]+\.[0-9]+))");
    std::smatch match;
    if (std::regex_search(line, match, re)) return match[1].str();
    return std::nullopt;
}

bool versionAtLeast(const std::string& actual, const std::string& minimum) {
    auto parse = [](const std::string& v) {
        std::vector<int> parts;
        std::stringstream ss(v);
        std::string item;
        while (std::getline(ss, item, '.')) {
            try {
                parts.push_back(std::stoi(item));
            } catch (...) {
                parts.push_back(0);
            }
        }
        return parts;
    };
    const auto a = parse(actual);
    const auto m = parse(minimum);
    for (size_t i = 0; i < m.size(); ++i) {
        const int av = i < a.size() ? a[i] : 0;
        if (av != m[i]) return av > m[i];
    }
    return true;
}

}  // namespace util
