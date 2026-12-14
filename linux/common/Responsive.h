#pragma once
// Develop › Responsive Design Mode (#155, docs/developer-tools.md), as
// air/OS's (src/ui/ResponsiveDesign.cpp, whose devices and agents these
// are): a tab's page laid out at a phone's, tablet's or chosen size inside
// the window, centred over a neutral background, with a bar above it. The
// view is simply given that size, so the page's viewport (innerWidth, media
// queries) is the device's; devicePixelRatio stays the display's.
#include <span>
#include <string>

namespace summit::desktop {

struct ResponsiveDevice {
    const char* name;
    int width, height;
    // The ResponsiveAgents() identifier of the device's own browser.
    const char* agent;
};
// The presets of the bar's device menu.
std::span<const ResponsiveDevice> ResponsiveDevices();

struct ResponsiveAgent {
    const char* id;
    const char* name;
    // Empty: the tab's normal user agent (Preferences').
    const char* agent;
};
// "device" (the chosen device's own browser), "summit" (the normal one) and
// mobile browsers.
std::span<const ResponsiveAgent> ResponsiveAgents();

// A tab's Responsive Design Mode.
struct ResponsiveState {
    bool active = false;
    // An index of ResponsiveDevices(), or -1 for a size typed in.
    int device = 0;
    int width = 393, height = 852;
    // A ResponsiveAgents() identifier.
    std::string agent = "device";
    bool operator==(const ResponsiveState&) const = default;
};
// The user agent the state gives its page; null when the page has its
// normal one (inactive, or "summit").
const char* ResponsiveUserAgent(const ResponsiveState&);
// Typed sizes are kept within these.
constexpr int kResponsiveMinimum = 50, kResponsiveMaximum = 8192;
// state with its size within the limits, and the device -1 when the size is
// not the device's (either way up).
ResponsiveState ResponsiveNormalized(ResponsiveState state);

} // namespace summit::desktop
