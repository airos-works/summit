#pragma once

#include "core/ContentBlockerService.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What Preferences says about the filter lists and My filters (#320, #907),
// the same on every platform that has the window.
namespace summit::filterlists {
using ListState = ContentBlockerService::ListState;

// The switches for what gets in the way of a page (#337), as
// ContentBlockerService::SetSwitch names them. Cookie notices are hidden
// unless turned off.
struct HidingSwitch {
    const char* name;
    const char* label;
    const char* text;
};
const std::array<HidingSwitch, 4>& HidingSwitches();

// "152,158".
std::string Count(size_t);
// "2 Dec 2026, 10:04" (local time); empty for 0.
std::string When(int64_t);

// "Ads", or "Added by you".
const char* GroupTitle(contentblocker::Category);
// The lists by group, in the order the window shows the groups.
std::vector<ListState> ByGroup(std::vector<ListState>);

std::string Title(const ListState&);
// The rules in use: empty while the list is off, a dash until it was converted.
std::string RulesText(const ListState&);
std::string UpdatedText(const ListState&);
// Two lines on the chosen list: version, homepage and languages; and its
// address, or why its last update failed.
std::string Details(const ListState&);
std::string Origin(const ListState&);
bool CanUpdate(const ListState&);
bool CanRemove(const ListState&);

// What the blocker is doing, or how many rules are in use.
std::string StatusText(const ContentBlockerService::Status&);

// The question at the first start, for the system's language ("German", or
// "" when its name is not known), and its answers. Empty without lists.
std::string RegionalOfferText(const std::vector<contentblocker::FilterList>&, const std::string& language);
inline constexpr const char* kRegionalYes = "Turn On";
inline constexpr const char* kRegionalNo = "No Thanks";

// How many lists are on, when the newest of them arrived, and how many could not be updated.
std::string Summary(const std::vector<ListState>&);

// Above the lines of My filters that are not applied, and one of them.
std::string ProblemsTitle(std::string_view text, size_t problems);
std::string ProblemText(size_t line, const std::string& reason);
}
