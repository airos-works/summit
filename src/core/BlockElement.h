#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Block Element… (#320, #907): what every platform does with the picker
// (resources/content-blocker/picker.js), which runs in the page's script
// world kWorld: the page neither sees it nor answers for it. What it reports
// was still made by the page (names of classes, addresses): text to show, and
// to check before it is a rule.
namespace summit::blockelement {
inline constexpr const char* kWorld = "summit-picker";
inline constexpr const char* kHint = "Click the element to block. ↑ and ↓ choose a larger or smaller one; Esc cancels.";
inline constexpr const char* kCannot = "Block Element does not work on this page.";

// The expressions for the world. source: BuiltInText("picker"); x and y: a
// first point, in the page's pixels.
std::string StartScript(const std::string& source, double x, double y);
std::string StateScript();
std::string PreviewScript(const std::string& selector);
// The overlay goes; keep: a selector whose elements stay hidden, until the
// lists are converted again and a load has the rule.
std::string FinishScript(const std::string& keep);

// Whether StartScript's answer says that the picker is there.
bool Started(std::string_view answer);
struct State {
    enum { Picking, Picked, Cancelled } state = Cancelled;
    // Selectors, most specific (fewest matches) first, and how many elements
    // of the page each matches.
    std::vector<std::pair<std::string, int>> candidates;
};
// Anything that is not the picker's answer is Cancelled.
State ParseState(std::string_view answer);
// How many elements PreviewScript hid; -1 for no selector.
int ParsePreview(std::string_view answer);

// The host a rule names ("www.example.com"): no user, port or brackets.
std::string RuleHost(std::string_view url);
std::string Rule(const std::string& host, const std::string& selector);
// The selector of a "domains##selector" rule.
std::string Selector(std::string_view rule);
// Whether the rule hides anything on a site: "example.com##.ad" does on
// www.example.com, "##.ad" everywhere.
bool AppliesTo(std::string_view rule, std::string_view host);
// Why it cannot be a rule, or "".
std::string Problem(const std::string& rule);

std::string CountText(int elements); // "1 element"
std::string PreviewText(int elements);
}
