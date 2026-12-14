#include "Responsive.h"

#include <algorithm>
#include <array>

namespace summit::desktop {
namespace {
// Sizes in CSS pixels, portrait, as the devices' browsers report them.
constexpr std::array<ResponsiveDevice, 4> kDevices {{
    { "iPhone 15", 393, 852, "safari-ios" },
    // iPadOS Safari asks for desktop sites: it sends the Mac's agent.
    { "iPad", 820, 1180, "safari-ipados" },
    { "Pixel 8", 412, 915, "chrome-android" },
    { "Desktop", 1280, 800, "summit" },
}};

// Fixed identities, as air/OS's: iOS Safari froze its OS token at 18_6,
// Chrome's reduced agent its Android version and model.
constexpr std::array<ResponsiveAgent, 5> kAgents {{
    { "device", "The device's", "" },
    { "summit", "Summit (normal)", "" },
    { "safari-ios", "Safari — iPhone", "Mozilla/5.0 (iPhone; CPU iPhone OS 18_6 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Mobile/15E148 Safari/604.1" },
    { "safari-ipados", "Safari — iPad", "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15" },
    { "chrome-android", "Chrome — Android", "Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Mobile Safari/537.36" },
}};
}

std::span<const ResponsiveDevice> ResponsiveDevices() { return kDevices; }
std::span<const ResponsiveAgent> ResponsiveAgents() { return kAgents; }

const char* ResponsiveUserAgent(const ResponsiveState& state)
{
    if (!state.active)
        return nullptr;
    std::string id = state.agent;
    if (id == "device")
        id = state.device >= 0 && state.device < static_cast<int>(kDevices.size()) ? kDevices[state.device].agent : "summit";
    for (const auto& agent : kAgents)
        if (id == agent.id)
            return *agent.agent ? agent.agent : nullptr;
    return nullptr;
}

ResponsiveState ResponsiveNormalized(ResponsiveState state)
{
    state.width = std::clamp(state.width, kResponsiveMinimum, kResponsiveMaximum);
    state.height = std::clamp(state.height, kResponsiveMinimum, kResponsiveMaximum);
    if (state.device >= static_cast<int>(kDevices.size()))
        state.device = -1;
    if (state.device >= 0) {
        const auto& device = kDevices[state.device];
        const bool matches = (state.width == device.width && state.height == device.height)
            || (state.width == device.height && state.height == device.width);
        if (!matches)
            state.device = -1;
    }
    bool known = false;
    for (const auto& agent : kAgents)
        known = known || state.agent == agent.id;
    if (!known)
        state.agent = "device";
    return state;
}

} // namespace summit::desktop
