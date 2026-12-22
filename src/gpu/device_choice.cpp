#include "gpu/device_choice.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <optional>

namespace vx::gpu {
namespace {

int rank(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 0;
    default: return 1;
    }
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string describeAll(const std::vector<DeviceReport>& devices) {
    std::string text;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const std::string missing = devices[i].missing();
        text += std::format("\n  [{}] {}: {}", i, devices[i].name, missing.empty() ? "ok" : "missing " + missing);
    }
    return text;
}

std::optional<std::size_t> findRequested(const std::vector<DeviceReport>& devices, std::string_view request) {
    std::size_t index = 0;
    const auto [end, error] = std::from_chars(request.data(), request.data() + request.size(), index);
    if (error == std::errc{} && end == request.data() + request.size())
        return index < devices.size() ? std::optional(index) : std::nullopt;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (lower(devices[i].name).find(lower(request)) != std::string::npos) return i;
    }
    return std::nullopt;
}

} // namespace

bool DeviceReport::isSuitable() const {
    return std::all_of(requirements.begin(), requirements.end(), [](const Requirement& r) { return r.met; });
}

std::string DeviceReport::missing() const {
    std::string text;
    for (const Requirement& r : requirements) {
        if (!r.met) text += (text.empty() ? "" : ", ") + std::string(r.name);
    }
    return text;
}

const char* toString(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete GPU";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated GPU";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual GPU";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU (software)";
    default: return "other";
    }
}

DeviceChoice chooseDevice(const std::vector<DeviceReport>& devices, std::string_view request) {
    if (devices.empty())
        throw Error("no Vulkan device found. Install a Vulkan driver for your GPU, or Mesa's lavapipe "
                    "(mesa-vulkan-drivers) for software rendering.");

    DeviceChoice choice;
    if (!request.empty()) {
        const auto index = findRequested(devices, request);
        if (!index)
            throw Error(std::format("--device {}: no such device. Available:{}", request, describeAll(devices)));
        if (!devices[*index].isSuitable())
            throw Error(std::format("--device {}: {} is missing {}", request, devices[*index].name,
                                    devices[*index].missing()));
        choice.index = *index;
        choice.reason = "requested with --device";
    } else {
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < devices.size(); ++i) {
            if (!devices[i].isSuitable()) continue;
            if (!best || rank(devices[i].type) > rank(devices[*best].type)) best = i;
        }
        if (!best)
            throw Error("no Vulkan device has everything this program needs:" + describeAll(devices));
        choice.index = *best;
        choice.reason = std::format("best suitable device type: {}", toString(devices[*best].type));
    }

    const VkPhysicalDeviceType type = devices[choice.index].type;
    if (type == VK_PHYSICAL_DEVICE_TYPE_CPU) choice.warning = "software rendering (no GPU): expect very low frame rates";
    else if (type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) choice.warning = "running on an integrated GPU";
    return choice;
}

} // namespace vx::gpu
