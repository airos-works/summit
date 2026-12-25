#include "core/FilterListText.h"
#include "Wording.h"
#include "core/TimeCompat.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <iterator>

namespace summit::filterlists {
using contentblocker::Category;
namespace {
constexpr Category kOrder[] = { Category::Ads, Category::Privacy, Category::Security, Category::Multipurpose, Category::Unbreak,
    Category::Regional, Category::CookieNotices, Category::Social, Category::Notices, Category::Chat, Category::Annoyances, Category::Custom };

// "https://easylist.to/" -> "easylist.to".
std::string Bare(std::string url)
{
    for (std::string_view scheme : { "https://", "http://" })
        if (url.starts_with(scheme)) url.erase(0, scheme.size());
    while (url.ends_with('/')) url.pop_back();
    return url;
}
}

const std::array<HidingSwitch, 4>& HidingSwitches()
{
    static constexpr std::array<HidingSwitch, 4> switches { {
        { "cookie-notices", "Hide cookie notices", "Cookie notices are hidden, never answered: a site then treats you as not "
            "having agreed. The shield button shows them again on a site." },
        { "chat", "Hide chat widgets", "Support and sales chat bubbles." },
        { "social", "Hide social media buttons and sign-in prompts", "Like and share buttons, embedded posts, and "
            "“Sign in with Google” or Facebook prompts. Sign-in pages still work." },
        { "notices", "Hide newsletter and open-in-app pop-ups", "Newsletter sign-up pop-ups, “Open in the app” banners and "
            "requests to show notifications." },
    } };
    return switches;
}

std::string Count(size_t value)
{
    auto text = std::to_string(value);
    for (int at = int(text.size()) - 3; at > 0; at -= 3) text.insert(size_t(at), ",");
    return text;
}

std::string When(int64_t when)
{
    static constexpr const char* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const auto time = static_cast<time_t>(when);
    std::tm local {};
    if (when <= 0 || !localtime_r(&time, &local)) return {};
    char text[64];
    std::snprintf(text, sizeof(text), "%d %s %d, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900, local.tm_hour, local.tm_min);
    return text;
}

const char* GroupTitle(Category category)
{
    return category == Category::Custom ? "Added by you" : contentblocker::CategoryName(category);
}

std::vector<ListState> ByGroup(std::vector<ListState> lists)
{
    const auto place = [](const ListState& state) { return std::ranges::find(kOrder, state.list.category) - std::begin(kOrder); };
    std::erase_if(lists, [&](const auto& state) { return place(state) == std::ssize(kOrder); });
    std::ranges::stable_sort(lists, {}, place);
    return lists;
}

std::string Title(const ListState& state) { return state.list.title.empty() ? state.list.name : state.list.title; }

std::string RulesText(const ListState& state)
{
    return !state.enabled ? "" : state.rules ? Count(state.rules) : "–";
}

std::string UpdatedText(const ListState& state)
{
    if (!state.leftOut.empty()) return "Not in use";
    if (!state.error.empty()) return "Failed: " + state.error;
    if (state.source == "built-in") return "Built into Summit";
    if (state.source == "file") return state.updated ? "From a file, " + When(state.updated) : "From a file";
    if (state.source == "downloaded" && state.updated) return When(state.updated);
    return state.enabled ? "Not downloaded yet" : "";
}

std::string Details(const ListState& state)
{
    auto text = Title(state);
    if (!state.version.empty()) text += " · version " + state.version;
    if (const auto home = Bare(state.homepage.empty() ? state.list.homepage : state.homepage); !home.empty()) text += " · " + home;
    std::string languages;
    for (const auto& language : state.list.languages) languages += (languages.empty() ? "" : ", ") + language;
    if (!languages.empty()) text += " · for " + languages;
    if (state.list.category != Category::Custom && !state.list.licence.empty()) text += " · " + state.list.licence;
    return text;
}

std::string Origin(const ListState& state)
{
    if (!state.leftOut.empty()) return state.leftOut;
    if (!state.error.empty()) {
        // One that never arrived has no copy to go on with.
        const bool copy = state.source == "built-in" || state.source == "file" || state.source == "downloaded";
        return "The last update failed (" + state.error + (copy ? "); the copy from before is in use." : "); nothing of this list is in use yet.");
    }
    if (state.source == "file") return "Added from a file.";
    return state.list.urls.empty() ? std::string() : "Address: " + state.list.urls.front();
}

bool CanUpdate(const ListState& state) { return state.enabled && state.source != "file"; }
bool CanRemove(const ListState& state) { return state.list.category == Category::Custom; }

std::string StatusText(const ContentBlockerService::Status& status)
{
    // What it does now before what went wrong: compiling many lists takes minutes.
    if (!status.activity.empty()) return status.activity;
    if (!status.error.empty()) return status.error;
    if (status.level == contentblocker::Level::Off)
        return "Blocking is off in normal windows (" SUMMIT_SETTINGS " › Privacy); private and Tor windows block at Standard.";
    if (status.active) return Count(status.networkRules + status.hidingRules) + " rules in use.";
    return "The lists are not in use yet.";
}

std::string RegionalOfferText(const std::vector<contentblocker::FilterList>& lists, const std::string& language)
{
    if (lists.empty()) return {};
    std::string titles;
    for (size_t i = 0; i < lists.size(); ++i)
        titles += (!i ? "" : i + 1 == lists.size() ? " and " : ", ") + (lists[i].title.empty() ? lists[i].name : lists[i].title);
    return "Summit can also block ads on " + (language.empty() ? std::string("local") : language) + " sites with " + titles + ".";
}

std::string Summary(const std::vector<ListState>& lists)
{
    size_t on = 0, failed = 0;
    int64_t updated = 0;
    for (const auto& state : lists) {
        if (!state.enabled) continue;
        ++on;
        failed += !state.error.empty();
        if (state.source == "downloaded") updated = std::max(updated, state.updated);
    }
    auto text = std::to_string(on) + (on == 1 ? " list on" : " lists on");
    if (on) text += updated ? ", updated " + When(updated) : ", as built into Summit";
    if (failed) text += "; " + std::to_string(failed) + " failed to update (see Filter Lists…)";
    return text + ".";
}

std::string ProblemsTitle(std::string_view text, size_t problems)
{
    if (problems) return problems == 1 ? "1 line is not applied:" : std::to_string(problems) + " lines are not applied:";
    return text.find_first_not_of(" \t\r\n") == text.npos ? "No rules of your own yet." : "Summit applies every rule.";
}

std::string ProblemText(size_t line, const std::string& reason) { return "Line " + std::to_string(line) + ": " + reason; }
}
