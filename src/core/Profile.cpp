#include "Profile.h"
#include "MemorySaver.h"
#include "TabGroups.h"
#include "TabOrganizer.h"
#include "EnergySaver.h"
#include "Bangs.h"
#include "AutoFill.h"
#include "AddressField.h"
#include "TimeCompat.h"
#include "FileLock.h"
#include "HistoryVisits.h"
#include "UserAgent.h"
#include "Address.h"
#include "Zoom.h"
#include "PrivacyStats.h"
#include "LinkPrivacy.h"
#include "SyncRecords.h"
#include "Favicon.h"
#include "Shortcuts.h"
#include "SpaceLock.h"
#include "TabHygiene.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace summit {
using nlohmann::json;

// One value of an object; what is missing or of another kind is the default.
template<typename T> static T Value(const json& object, const char* name, T otherwise)
{
    const auto found = object.find(name);
    if (found == object.end()) return otherwise;
    try { return found->get<T>(); } catch (const json::exception&) { return otherwise; }
}
static std::string Value(const json& object, const char* name, const char* otherwise) { return Value(object, name, std::string(otherwise)); }

// Translation choices (#334).
static bool TranslationLanguage(const std::string& code)
{
    return !code.empty() && code.size() <= 12 && std::all_of(code.begin(), code.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
    });
}
static TranslationPreferences TranslationFromJSON(const json& value)
{
    TranslationPreferences preferences;
    if (auto offer = value.find("offer"); offer != value.end() && offer->is_boolean()) preferences.offer = *offer;
    if (auto blend = value.find("autoBlendIn"); blend != value.end() && blend->is_boolean()) preferences.autoBlendIn = *blend;
    if (auto keep = value.find("keepHistory"); keep != value.end() && keep->is_boolean()) preferences.keepHistory = *keep;
    if (auto target = value.find("target"); target != value.end() && target->is_string()
        && (target->get<std::string>().empty() || TranslationLanguage(*target)))
        preferences.target = *target;
    for (auto [key, field] : { std::pair { "always", &preferences.always }, std::pair { "never", &preferences.never } })
        if (auto list = value.find(key); list != value.end() && list->is_array() && list->size() <= 1000)
            for (const auto& code : *list)
                if (code.is_string() && TranslationLanguage(code)) field->insert(code.get<std::string>());
    if (auto sites = value.find("neverSites"); sites != value.end() && sites->is_array() && sites->size() <= 10000)
        for (const auto& site : *sites)
            if (site.is_string())
                if (auto host = CrossSiteCookieSite(site.get<std::string>()); !host.empty()) preferences.neverSites.insert(host);
    if (auto history = value.find("history"); history != value.end() && history->is_array())
        for (const auto& item : *history) {
            if (preferences.history.size() >= TranslationPreferences::kHistoryLimit) break;
            if (!item.is_object()) continue;
            TranslationHistoryItem entry {Value(item, "from", ""), Value(item, "to", ""), Value(item, "text", ""),
                Value(item, "result", ""), Value(item, "time", int64_t(0))};
            if (!TranslationLanguage(entry.from) || !TranslationLanguage(entry.to) || entry.text.empty()
                || entry.text.size() > TranslationPreferences::kHistoryTextLimit
                || entry.result.size() > 4 * TranslationPreferences::kHistoryTextLimit) continue;
            preferences.history.push_back(std::move(entry));
        }
    return preferences;
}
// A theme of a newer version, with more in it, is read as far as this one
// knows it.
static std::optional<SpaceTheme> ThemeFromJSON(const json& value)
{
    SpaceTheme theme;
    if (!value.is_object()) return {};
    if (auto colors = value.find("colors"); colors != value.end() && colors->is_array())
        for (const auto& color : *colors)
            if (uint32_t rgb = 0; theme.colors.size() < kMaxThemeColors && color.is_string() && ParseThemeColor(color.get<std::string>(), rgb))
                theme.colors.push_back(rgb);
    if (theme.colors.empty()) return {};
    auto number = [&](const char* name, int otherwise, int most) {
        const auto found = value.find(name);
        return found != value.end() && found->is_number_integer() ? int(std::clamp<int64_t>(found->get<int64_t>(), 0, most)) : otherwise;
    };
    theme.angle = number("angle", theme.angle, 359);
    theme.strength = number("strength", theme.strength, 100);
    theme.grain = number("grain", theme.grain, 100);
    // As it was written, not found anew: it says which colour the space had.
    theme.color = Value(value, "color", "");
    return theme;
}
static json ThemeToJSON(const SpaceTheme& theme)
{
    json colors = json::array();
    for (uint32_t color : theme.colors) colors.push_back(ThemeColorText(color));
    return {{"colors", std::move(colors)}, {"angle", theme.angle}, {"strength", theme.strength}, {"grain", theme.grain}, {"color", theme.color}};
}
static json TranslationToJSON(const TranslationPreferences& preferences)
{
    json history = json::array();
    for (const auto& item : preferences.history)
        history.push_back({{"from", item.from}, {"to", item.to}, {"text", item.text}, {"result", item.result}, {"time", item.time}});
    return {{"offer", preferences.offer}, {"autoBlendIn", preferences.autoBlendIn}, {"target", preferences.target}, {"always", preferences.always},
        {"never", preferences.never}, {"neverSites", preferences.neverSites}, {"keepHistory", preferences.keepHistory},
        {"history", history}};
}

static SinceLastVisitPreferences SinceLastVisitFromJSON(const json& value)
{
    SinceLastVisitPreferences preferences;
    if (auto enabled = value.find("enabled"); enabled != value.end() && enabled->is_boolean()) preferences.enabled = *enabled;
    if (auto style = value.find("style"); style != value.end() && style->is_string()
        && (*style == "tint" || *style == "marks" || *style == "count"))
        preferences.style = *style;
    // 0 is "never"; any other number takes the nearest listed time.
    if (auto keep = value.find("keepDays"); keep != value.end() && keep->is_number()) {
        const double wanted = keep->get<double>();
        if (wanted <= 0) {
            preferences.keepDays = 0;
        } else {
            double distance = -1;
            for (int choice : SinceLastVisitPreferences::kKeepChoices)
                if (choice > 0 && (distance < 0 || std::abs(choice - wanted) < distance)) {
                    distance = std::abs(choice - wanted);
                    preferences.keepDays = choice;
                }
        }
    }
    return preferences;
}
static json SinceLastVisitToJSON(const SinceLastVisitPreferences& preferences)
{
    return {{"enabled", preferences.enabled}, {"style", preferences.style}, {"keepDays", preferences.keepDays}};
}

TranslationOffer DecideTranslation(const TranslationPreferences& preferences, const std::string& language, const std::string& site,
    bool blendingInWithModels)
{
    // A site's rule covers its subdomains.
    for (std::string host = site; !host.empty();) {
        if (preferences.neverSites.contains(host)) return TranslationOffer::None;
        const auto dot = host.find('.');
        if (dot == std::string::npos) break;
        host.erase(0, dot + 1);
    }
    if (preferences.never.contains(language)) return TranslationOffer::None;
    if (preferences.always.contains(language)) return TranslationOffer::Automatic;
    if (preferences.autoBlendIn && blendingInWithModels) return TranslationOffer::AutomaticLocal;
    return preferences.offer ? TranslationOffer::Offer : TranslationOffer::None;
}

// A newer Summit's profile, which this one leaves as it is.
static constexpr const char* kUnknownVersion = "Unknown profile version";
static constexpr const char* kUnreadable = "The profile file cannot be read. Another program may be using it.";
bool SyncAuthorizationURL(std::string_view url)
{
    if (url.starts_with("http://127.0.0.1:53682/")) return true;
    // OAuth consent and sign-in redirects carry state, a challenge or a
    // nested return URL. The loopback port also survives URL escaping.
    return url.starts_with("https://accounts.google.com/") && (url.find("53682") != url.npos
        || url.starts_with("https://accounts.google.com/o/oauth2/"));
}

static json EncodePage(const PageRecord& page)
{
    if (SyncAuthorizationURL(page.url)) return {{"url", "about:blank"}, {"title", ""}};
    json item = json::object();
    item["url"] = page.url;
    item["title"] = page.title;
    if (page.visited) item["visited"] = page.visited;
    if (page.visits > 1 || page.visitCountKnown) item["visits"] = page.visits;
    if (page.visitCountKnown) item["visitCountKnown"] = true;
    if (!page.earlier.empty()) item["earlier"] = page.earlier;
    if (!page.visitTimes.empty()) item["visitTimes"] = page.visitTimes;
    if (!page.visitTransitions.empty()) item["visitTransitions"] = page.visitTransitions;
    if (!page.visitReferrers.empty()) item["visitReferrers"] = page.visitReferrers;
    if (page.bar) item["bar"] = true;
    return item;
}
// A tab that is open or was closed: without the user name and password of its address. The site asks again when the
// tab comes back.
static json EncodeTab(const PageRecord& tab)
{
    auto item = EncodePage(tab);
    if (tab.url.find('@') != std::string::npos) {
        // A page without a title has its address as one.
        for (const char* name : { "url", "title" })
            if (auto text = item.find(name); text != item.end() && *text == tab.url) *text = WithoutUserInfo(tab.url);
    }
    return item;
}
static json Encode(const std::vector<PageRecord>& pages, json (*encode)(const PageRecord&) = EncodePage)
{
    json result = json::array();
    result.get_ref<json::array_t&>().reserve(pages.size());
    for (const auto& page : pages) result.push_back(encode(page));
    return result;
}
// Tabs (#627): each with its back/forward list ("sessionState", base64),
// within kMaxTabSessionState a tab and budget for the profile file's tabs
// together; a tab beyond either keeps its address only.
// Whether an address in an engine's session state has a user name or a password (https://name:password@host/). The
// state is the engine's own format, with each address as it is.
static bool StateHasUserInfo(std::string_view state)
{
    constexpr std::string_view ends("/?#\"'<> \0", 9);
    for (size_t at = 0; (at = state.find("://", at)) != std::string_view::npos;) {
        at += 3;
        const auto host = state.substr(at, state.substr(at, 1024).find_first_of(ends));
        if (host.size() < 1024 && host.find('@') != std::string_view::npos) return true;
    }
    return false;
}

static bool KeepTabState(const PageRecord& tab, size_t& budget)
{
    const size_t size = tab.sessionState.size();
    if (!size || size > kMaxTabSessionState || size > budget || SyncAuthorizationURL(tab.url)) return false;
    // A tab whose list names a password comes back with its page only.
    if (StateHasUserInfo(tab.sessionState)) return false;
    budget -= size;
    return true;
}

static void LimitClosedTabStates(std::vector<ClosedSession>& sessions)
{
    // Live windows have their own state. Bound the closed lists even between
    // saves, in the same order as Serialize. Release the storage as well.
    size_t budget = kMaxSessionStateTotal;
    for (auto it = sessions.rbegin(); it != sessions.rend(); ++it)
        for (auto& tab : it->tabs)
            if (!KeepTabState(tab, budget)) std::string().swap(tab.sessionState);
}

// A closed tab's place within what the profile file may hold: what is too long
// or damaged is left out. Null when nothing is left.
static std::shared_ptr<const ClosedPlace> CheckedPlace(ClosedPlace place)
{
    const auto fits = [](const std::string& text, size_t most) { return text.size() <= most && text.find('\0') == std::string::npos; };
    if (place.pinned) {
        // A pin is in no group.
        place.groups.clear();
        if (!fits(place.pinTarget, 65536) || SyncAuthorizationURL(place.pinTarget)) place.pinTarget.clear();
        if (!fits(place.pinTitle, 1024)) place.pinTitle.clear();
        if (place.pinFolder) {
            place.pinFolder->title = CleanTabName(place.pinFolder->title);
            place.pinFolder->icon = CleanTabIcon(place.pinFolder->icon);
            if (!fits(place.pinFolder->color, 16)) place.pinFolder->color.clear();
        }
    } else {
        place.pinTarget.clear();
        place.pinTitle.clear();
        place.pinFolder.reset();
    }
    if (place.groups.size() > static_cast<size_t>(groups::kMaxDepth)
        || std::any_of(place.groups.begin(), place.groups.end(), [&](const auto& group) { return !fits(group.title, 1024) || !fits(group.color, 16); }))
        place.groups.clear();
    // Longer than an id is: no space's.
    if (!fits(place.space, kMaxSpaceID)) place.space.clear();
    if (place == ClosedPlace {}) return nullptr;
    return std::make_shared<const ClosedPlace>(std::move(place));
}

static size_t PlaceBytes(const PageRecord& tab)
{
    if (!tab.closedPlace) return 0;
    const auto& place = *tab.closedPlace;
    size_t bytes = place.pinTarget.size() + place.pinTitle.size() + place.space.size();
    if (place.pinFolder) bytes += place.pinFolder->title.size() + place.pinFolder->icon.size();
    for (const auto& group : place.groups) bytes += group.title.size();
    return bytes;
}

static void EncodePlace(json& item, const ClosedPlace& place)
{
    if (place.pinned) item["pinned"] = true;
    if (!place.pinTarget.empty()) item["pinTarget"] = place.pinTarget;
    if (!place.pinTitle.empty()) item["pinTitle"] = place.pinTitle;
    if (place.pinFolder) item["pinFolder"] = {{"title", place.pinFolder->title}, {"icon", place.pinFolder->icon}, {"color", place.pinFolder->color}};
    for (const auto& group : place.groups) item["groups"].push_back({{"title", group.title}, {"color", group.color}});
    if (place.container) item["container"] = place.container;
    if (!place.space.empty()) item["space"] = place.space;
    if (place.selected) item["selected"] = true;
}

static std::shared_ptr<const ClosedPlace> DecodePlace(const json& item)
{
    const auto text = [](const json& from, const char* name) {
        const auto found = from.is_object() ? from.find(name) : from.end();
        return from.is_object() && found != from.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    ClosedPlace place;
    if (auto pinned = item.find("pinned"); pinned != item.end() && pinned->is_boolean()) place.pinned = pinned->get<bool>();
    place.pinTarget = text(item, "pinTarget");
    place.pinTitle = text(item, "pinTitle");
    if (auto folder = item.find("pinFolder"); folder != item.end() && folder->is_object())
        place.pinFolder = ClosedPlace::Folder { text(*folder, "title"), text(*folder, "icon"), text(*folder, "color") };
    if (auto around = item.find("groups"); around != item.end() && around->is_array() && around->size() <= static_cast<size_t>(groups::kMaxDepth))
        for (const auto& group : *around) {
            if (!group.is_object()) { place.groups.clear(); break; }
            place.groups.push_back({ text(group, "title"), text(group, "color") });
        }
    if (auto container = item.find("container"); container != item.end() && container->is_number_unsigned()
        && container->get<uint64_t>() <= UINT32_MAX) place.container = container->get<uint32_t>();
    place.space = text(item, "space");
    if (auto selected = item.find("selected"); selected != item.end() && selected->is_boolean()) place.selected = selected->get<bool>();
    return CheckedPlace(std::move(place));
}

// Whether Decode() takes a page. A tab may show an address that is longer (a
// picture in a data: address): it is kept as a new tab, since the lists beside
// the tabs count them.
static bool Storable(const std::string& url, const std::string& title)
{
    return url.size() <= 65536 && title.size() <= 65536 && url.find('\0') == std::string::npos;
}
static json EncodeTabs(const std::vector<PageRecord>& tabs, size_t& budget)
{
    json result = json::array();
    result.get_ref<json::array_t&>().reserve(tabs.size());
    for (const auto& tab : tabs) {
        if (!Storable(tab.url, tab.title)) {
            result.push_back({{"url", "summit:home"}, {"title", ""}});
            continue;
        }
        auto item = EncodeTab(tab);
        if (KeepTabState(tab, budget)) item["sessionState"] = Base64(tab.sessionState);
        if (!tab.tabName.empty()) item["name"] = tab.tabName;
        if (!tab.tabIcon.empty()) item["icon"] = tab.tabIcon;
        if (tab.closedPlace) EncodePlace(item, *tab.closedPlace);
        result.push_back(std::move(item));
    }
    return result;
}
void MoveSessionAddress(std::string& state, std::string_view from, std::string_view to)
{
    const auto length = [](size_t size) {
        return std::string { char(size & 0xff), char(size >> 8 & 0xff), char(size >> 16 & 0xff), char(size >> 24 & 0xff) };
    };
    const std::string before = length(from.size()) + std::string(from), after = length(to.size()) + std::string(to);
    for (size_t at = 0; (at = state.find(before, at)) != std::string::npos; at += after.size()) state.replace(at, before.size(), after);
}
static void DecodeTabStates(const json& value, std::vector<PageRecord>& tabs)
{
    for (size_t i = 0; i < tabs.size() && i < value.size(); ++i) {
        if (auto name = value[i].find("name"); name != value[i].end() && name->is_string()) tabs[i].tabName = CleanTabName(name->get_ref<const std::string&>());
        if (auto icon = value[i].find("icon"); icon != value[i].end() && icon->is_string()) tabs[i].tabIcon = CleanTabIcon(icon->get_ref<const std::string&>());
        auto state = value[i].find("sessionState");
        if (state == value[i].end() || !state->is_string() || state->get_ref<const std::string&>().size() > kMaxTabSessionState / 3 * 4 + 4)
            continue;
        auto decoded = linkprivacy::Base64Decode(state->get_ref<const std::string&>());
        if (decoded && decoded->size() <= kMaxTabSessionState)
            tabs[i].sessionState = std::move(*decoded);
    }
}
// Entries that FromJSON() left out of the file it reads now.
static thread_local size_t leftOutNow = 0;
static PageRecord DecodePage(const json& item)
{
    const auto& url = item.at("url").get_ref<const std::string&>();
    const auto& title = item.at("title").get_ref<const std::string&>();
    if (!Storable(url, title)) throw std::runtime_error("Invalid profile text");
    PageRecord page{url, title};
    if (auto visited = item.find("visited"); visited != item.end()) page.visited = visited->get<int64_t>();
    if (auto bar = item.find("bar"); bar != item.end()) page.bar = bar->get<bool>();
    if (auto visits = item.find("visits"); visits != item.end()) page.visits = std::clamp(visits->get<int>(), 0, 1000000);
    if (auto known = item.find("visitCountKnown"); known != item.end()) page.visitCountKnown = known->get<bool>();
    if (auto earlier = item.find("earlier"); earlier != item.end() && earlier->is_array()) {
        for (const auto& time : *earlier) {
            if (page.earlier.size() >= kMaxEarlierVisits) break;
            if (time.is_number_integer() && time.get<int64_t>() > 0) page.earlier.push_back(time.get<int64_t>());
        }
    }
    if (auto times = item.find("visitTimes"); times != item.end()) {
        if (!times->is_array() || times->size() > kMaxHistoryVisitTimes)
            throw std::runtime_error("Invalid history visit list");
        for (const auto& time : *times) {
            if (!time.is_number_integer() || (time.is_number_unsigned() && time.get<uint64_t>() > uint64_t(INT64_MAX)))
                throw std::runtime_error("Invalid history visit time");
            page.visitTimes.push_back(time.get<int64_t>());
        }
    }
    if (auto transitions = item.find("visitTransitions"); transitions != item.end()) {
        if (!transitions->is_array() || transitions->size() > kMaxHistoryVisitTimes * 9)
            throw std::runtime_error("Invalid history visit transitions");
        for (const auto& visit : *transitions) {
            if (!visit.is_array() || visit.size() != 2 || !visit[0].is_number_integer() || !visit[1].is_number_integer()
                || (visit[0].is_number_unsigned() && visit[0].get<uint64_t>() > uint64_t(INT64_MAX))
                || (!visit[1].is_number_unsigned() && visit[1].get<int64_t>() < 0) || visit[1].get<uint64_t>() > UINT32_MAX)
                throw std::runtime_error("Invalid history visit transition");
            page.visitTransitions.emplace_back(visit[0].get<int64_t>(), visit[1].get<uint32_t>());
        }
    }
    if (auto referrers = item.find("visitReferrers"); referrers != item.end() && referrers->is_array()
        && referrers->size() <= kMaxHistoryVisitTimes) {
        for (const auto& visit : *referrers)
            if (visit.is_array() && visit.size() == 2 && visit[0].is_number_integer() && visit[1].is_number_integer())
                page.visitReferrers.emplace_back(visit[0].get<int64_t>(), visit[1].get<int64_t>());
    }
    if (item.contains("visitTimes") || item.contains("visitTransitions")) SetHistoryVisitTimes(page, HistoryVisitTimes(page));
    return page;
}
// One entry that is too long or odd, or too many of them, never costs the
// file: it is left out, and the others stay. Tabs: a new tab in its place.
static std::vector<PageRecord> Decode(const json& value, size_t limit, bool tabs = false)
{
    if (!value.is_array()) throw std::runtime_error("Invalid profile list");
    std::vector<PageRecord> pages;
    pages.reserve(std::min(value.size(), limit));
    for (const auto& item : value) {
        if (pages.size() >= limit) {
            ++leftOutNow;
            break;
        }
        try {
            pages.push_back(DecodePage(item));
        } catch (const std::exception&) {
            ++leftOutNow;
            if (tabs) pages.push_back({"summit:home", ""});
        }
    }
    return pages;
}
// Of a window; one with more is kept with the first of them.
static constexpr size_t kMaxWindowTabs = 20000;
// Reads one part of the file; what is odd in it is left out.
template<typename Part> static void Odd(Part part)
{
    try { part(); } catch (const std::exception&) { ++leftOutNow; }
}
// The archive (#1355). An older version reads recentlyCleaned, which may have
// kOlderCleaned entries, and carries archivedTabs along as it was. So what it
// removed shows in the first list only, and in the history: an entry whose
// page was there has that visit's time ("seen").
static constexpr size_t kOlderCleaned = 100;
static constexpr size_t kMaxHistoryPages = 2000;
static std::string SpaceOf(const PageRecord& page) { return page.closedPlace ? page.closedPlace->space : std::string(); }
static std::shared_ptr<const ClosedPlace> PlaceIn(const std::string& space, uint32_t container = 0)
{
    ClosedPlace place;
    place.space = space;
    place.container = container;
    return CheckedPlace(std::move(place));
}
// Apart from archivedTabs, whose entries a version that doesn't know the
// container writes without it: {ArchiveID: container}.
static json EncodeArchiveContainers(const std::vector<PageRecord>& pages)
{
    json list = json::object();
    for (const auto& page : pages) if (const auto container = ContainerOf(page)) list[ArchiveID(page)] = container;
    return list;
}
static void DecodeArchiveContainers(const json& list, std::vector<PageRecord>& pages)
{
    if (!list.is_object() || list.empty()) return;
    for (auto& page : pages)
        if (const auto found = list.find(ArchiveID(page)); found != list.end() && found->is_number_unsigned() && found->get<uint64_t>() <= UINT32_MAX)
            page.closedPlace = PlaceIn(SpaceOf(page), found->get<uint32_t>());
}
static json EncodeArchive(const std::vector<PageRecord>& pages, const std::vector<PageRecord>& history)
{
    std::unordered_map<std::string_view, int64_t> seen;
    for (const auto& page : pages) seen.emplace(page.url, 0);
    if (!seen.empty())
        for (const auto& page : history)
            if (auto found = seen.find(page.url); found != seen.end()) found->second = page.visited;
    json list = json::array();
    for (const auto& page : pages) {
        auto item = EncodeTab(page);
        if (const auto space = SpaceOf(page); !space.empty()) item["space"] = space;
        if (const auto visited = seen[page.url]) item["seen"] = visited;
        list.push_back(std::move(item));
    }
    return list;
}
static std::vector<PageRecord> DecodeArchive(const json& value, std::vector<PageRecord> recent, const std::vector<PageRecord>& history)
{
    struct Entry { PageRecord page; int64_t seen = 0; bool there = false; };
    std::vector<Entry> all;
    for (const auto& item : value) {
        if (all.size() >= Profile::kMaxRecentlyCleaned) break;
        try {
            Entry entry { DecodePage(item) };
            if (auto space = item.find("space"); space != item.end() && space->is_string()) entry.page.closedPlace = PlaceIn(*space);
            if (auto seen = item.find("seen"); seen != item.end() && seen->is_number_integer()) entry.seen = *seen;
            all.push_back(std::move(entry));
        } catch (const std::exception&) {
            ++leftOutNow;
        }
    }
    if (all.empty()) return recent;
    // The older version's list: some of the latest, in their order, then its own.
    const size_t first = all.size() - std::min(all.size(), kOlderCleaned), latest = all.size() - first;
    size_t next = first, kept = 0;
    std::vector<PageRecord> added;
    for (auto& page : recent) {
        size_t at = next;
        while (at < all.size() && (all[at].page.url != page.url || all[at].page.visited != page.visited)) ++at;
        if (at == all.size()) {
            added.push_back(std::move(page));
            continue;
        }
        all[at].there = true;
        next = at + 1;
        ++kept;
    }
    // Its own may have pushed the first of them out.
    const size_t pushed = latest + added.size() > kOlderCleaned ? latest + added.size() - kOlderCleaned : 0;
    std::unordered_set<std::string_view> visited;
    for (const auto& page : history) visited.insert(page.url);
    // Neither are pages gone that a full history had no room for any more.
    const int64_t oldest = history.size() >= kMaxHistoryPages ? history.back().visited : 0;
    const auto forgotten = [&](const Entry& entry) { return entry.seen && entry.seen > oldest && !visited.contains(entry.page.url); };
    // None left: cleared, unless the history shows that it was not.
    if (!kept && (pushed < latest || std::none_of(all.begin(), all.end(), [&](const Entry& entry) { return entry.seen && visited.contains(entry.page.url); })))
        return added;
    std::vector<PageRecord> pages;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].there || ((i < first + pushed) && !forgotten(all[i]))) pages.push_back(std::move(all[i].page));
    pages.insert(pages.end(), std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
    if (pages.size() > Profile::kMaxRecentlyCleaned) pages.erase(pages.begin(), pages.end() - Profile::kMaxRecentlyCleaned);
    return pages;
}
// Whether a list is full; what comes after is left out.
static bool Full(size_t size, size_t limit) { return size >= limit && ++leftOutNow; }
// Folders have "children", bookmarks "url", separators "separator": true.
static json EncodeBookmarks(const std::vector<BookmarkNode>& nodes)
{
    json result = json::array();
    for (const auto& node : nodes) {
        json item = {{"title", node.title}, {"id", node.id}};
        if (node.folder) item["children"] = EncodeBookmarks(node.children);
        else if (node.separator) item["separator"] = true;
        else item["url"] = node.url;
        if (node.added) item["added"] = node.added;
        if (node.modified > 0) item["modified"] = node.modified;
        if (!node.origin.Empty()) item["origin"] = {{"scope", node.origin.scope}, {"guid", node.origin.guid}, {"id", node.origin.id}};
        if (!node.metadata.description.empty()) item["description"] = node.metadata.description;
        if (!node.metadata.tags.empty()) item["tags"] = node.metadata.tags;
        if (!node.folder && !node.separator && !node.metadata.keywords.empty()) {
            item["keywords"] = json::array();
            for (const auto& keyword : node.metadata.keywords)
                item["keywords"].push_back({{"name", keyword.name}, {"postData", keyword.postData}, {"charset", keyword.charset}});
        }
        result.push_back(std::move(item));
    }
    return result;
}
// Unusable entries are dropped rather than failing the profile; so are
// folders nested deeper than kMaxBookmarkDepth and anything past the limits.
static void DecodeBookmarks(const json& value, BookmarkNode& folder, size_t depth, size_t& bookmarks, size_t& folders,
    size_t& separators)
{
    if (!value.is_array()) return;
    for (const auto& item : value) {
        if (!item.is_object()) continue;
        auto title = item.find("title");
        if (title == item.end() || !title->is_string() || title->get_ref<const std::string&>().size() > 65536) continue;
        BookmarkNode node;
        node.title = title->get<std::string>();
        if (auto id = item.find("id"); id != item.end() && id->is_number_integer() && !id->is_number_unsigned())
            node.id = id->get<int64_t>();
        else if (id != item.end() && id->is_number_unsigned() && id->get<uint64_t>() < uint64_t(INT64_MAX))
            node.id = int64_t(id->get<uint64_t>());
        if (auto origin = item.find("origin"); origin != item.end() && origin->is_object()
            && origin->contains("scope") && (*origin)["scope"].is_string()
            && origin->contains("guid") && (*origin)["guid"].is_string()
            && origin->contains("id") && (*origin)["id"].is_number_integer())
            node.origin = NormalizeBookmarkOrigin({(*origin)["scope"].get<std::string>(), (*origin)["guid"].get<std::string>(), (*origin)["id"].get<int64_t>()});
        if (auto added = item.find("added"); added != item.end() && added->is_number_integer()) node.added = added->get<int64_t>();
        if (auto modified = item.find("modified"); modified != item.end() && modified->is_number_integer()
            && (!modified->is_number_unsigned() || modified->get<uint64_t>() <= uint64_t(INT64_MAX)))
            node.modified = std::max(int64_t(0), modified->get<int64_t>());
        if (auto children = item.find("children"); children != item.end()) {
            if (depth + 1 > kMaxBookmarkDepth || folders >= kMaxBookmarkFolders) {
                ++leftOutNow;
                continue;
            }
            node.folder = true;
            ++folders;
            DecodeBookmarks(*children, node, depth + 1, bookmarks, folders, separators);
        } else if (auto separator = item.find("separator"); separator != item.end() && *separator == true) {
            if (separators >= kMaxBookmarkSeparators) continue;
            node.separator = true;
            ++separators;
        } else {
            auto url = item.find("url");
            if (url == item.end() || !url->is_string() || bookmarks >= kMaxBookmarks || !IsBookmarkableURL(url->get_ref<const std::string&>())) {
                ++leftOutNow;
                continue;
            }
            node.url = url->get<std::string>();
            ++bookmarks;
        }
        if (!node.separator) {
            if (auto description = item.find("description"); description != item.end() && description->is_string())
                node.metadata.description = description->get<std::string>();
            if (auto tags = item.find("tags"); tags != item.end() && tags->is_array()) {
                for (const auto& tag : *tags) {
                    if (tag.is_string()) node.metadata.tags.push_back(tag.get<std::string>());
                    if (node.metadata.tags.size() == kMaxBookmarkTags) break;
                }
            }
            if (!node.folder) {
                if (auto keywords = item.find("keywords"); keywords != item.end() && keywords->is_array()) {
                    for (const auto& keyword : *keywords) {
                        if (!keyword.is_object() || !keyword.contains("name") || !keyword["name"].is_string()) continue;
                        BookmarkKeyword value{keyword["name"].get<std::string>(), {}, {}};
                        if (keyword.contains("postData") && keyword["postData"].is_string()) value.postData = keyword["postData"].get<std::string>();
                        if (keyword.contains("charset") && keyword["charset"].is_string()) value.charset = keyword["charset"].get<std::string>();
                        node.metadata.keywords.push_back(std::move(value));
                        if (node.metadata.keywords.size() == kMaxBookmarkKeywords) break;
                    }
                }
            }
            node.metadata = NormalizeBookmarkMetadata(std::move(node.metadata));
        }
        folder.children.push_back(std::move(node));
    }
}
// The whole file, or nullopt when it cannot be opened or read to its end:
// that says nothing about what is in it.
static std::optional<std::string> ReadProfileFile(const std::filesystem::path& path, size_t limit)
{
    std::string data;
    // The size is only a hint. The file may be replaced or grow before
    // we finish reading it. CanRead passes zero and needs no allocation hint.
    if (limit) {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (!error && size <= limit) data.reserve(static_cast<size_t>(size));
    }
    char part[65536];
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    DWORD count = 0;
    BOOL read;
    while ((read = ReadFile(file, part, sizeof part, &count, nullptr)) && count && data.size() <= limit) data.append(part, count);
    CloseHandle(file);
    if (!read) return std::nullopt;
#else
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) return std::nullopt;
    ssize_t count;
    while (((count = read(file, part, sizeof part)) > 0 || (count < 0 && errno == EINTR)) && data.size() <= limit)
        if (count > 0) data.append(part, static_cast<size_t>(count));
    close(file);
    if (count < 0) return std::nullopt;
#endif
    return data;
}
// Neither written nor read beyond this.
static constexpr size_t kMaxProfileFile = 64 * 1024 * 1024;
// Whether something has this name, also when nobody may say what.
static bool Present(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::exists(path, error) || error;
}
bool Profile::CanRead(const std::filesystem::path& path)
{
    return ReadProfileFile(path, 0).has_value();
}
Profile Profile::Load(const std::filesystem::path& path, std::string& error)
{
    error.clear();
    try {
        if (!Present(path)) return {};
        json document;
        {
            const auto data = ReadProfileFile(path, kMaxProfileFile);
            if (!data) throw std::runtime_error(kUnreadable);
            if (data->size() > kMaxProfileFile) throw std::runtime_error("Profile is too large");
            document = json::parse(*data);
        }
        // Release the file buffer before decoding tabs and their session state.
        return FromJSON(document, error);
    } catch (const std::exception& e) { error = e.what(); return {}; }
}

// Synced settings that a version from before 25 December 2026 drops from the file.
static constexpr const char* kLaterSettings[] = { "spaceHours", "neverSuggest", "sidebarSide", "smallWindowHours", "pageTweakLooks", "readerLook" };
static std::string NewerSettings(const json& document);
// Pinned tabs (#1030): what is empty is left out, so that a pin has one form.
static json EncodePins(const PinMap& pins)
{
    json list = json::object();
    for (const auto& [id, pin] : pins) {
        json item { { "space", pin.space }, { "position", pin.position } };
        const auto text = [&](const char* name, const std::string& value) { if (!value.empty()) item[name] = value; };
        if (pin.folder) item["folder"] = true;
        text("url", pin.url);
        text("title", pin.title);
        text("pageTitle", pin.pageTitle);
        text("icon", pin.icon);
        text("color", pin.color);
        text("parent", pin.parent);
        text("container", pin.container);
        list[id] = std::move(item);
    }
    return list;
}
static PinMap DecodePins(const json& list)
{
    PinMap pins;
    for (const auto& [id, item] : list.items()) {
        if (!item.is_object()) continue;
        Pin pin;
        const auto text = [&](const char* name) {
            const auto found = item.find(name);
            return found != item.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        pin.folder = Value(item, "folder", false);
        pin.position = Value(item, "position", int64_t { 0 });
        pin.url = text("url");
        pin.title = text("title");
        pin.pageTitle = text("pageTitle");
        pin.icon = text("icon");
        pin.color = text("color");
        pin.space = text("space");
        pin.parent = text("parent");
        pin.container = text("container");
        pins.emplace(id, std::move(pin));
    }
    NormalizePins(pins);
    return pins;
}
Profile Profile::FromJSON(const json& j, std::string& error)
{
    error.clear();
    Profile profile;
    leftOutNow = 0;
    try {
        if (j.at("version") != 1) throw std::runtime_error(kUnknownVersion);
        if (auto receipt = j.find("syncReceipt"); receipt != j.end() && receipt->is_string()) {
            const auto& text = receipt->get_ref<const std::string&>();
            if (text.size() == 32 && text.find_first_not_of("0123456789abcdef") == text.npos)
                profile.syncReceipt = text;
        }
        profile.saves = Value(j, "saves", uint64_t { 0 });
        profile.newerSettings = NewerSettings(j);
        const auto lost = j.find("lostSettings");
        for (const char* name : kLaterSettings)
            if (!j.contains(name) || (lost != j.end() && lost->is_array() && std::find(lost->begin(), lost->end(), name) != lost->end())) profile.lostSettings.insert(name);
        profile.lastClosedSessionID = Value(j, "lastClosedSessionID", uint64_t { 0 });
        if (auto closed = j.find("closedSessions"); closed != j.end() && closed->is_array()) {
            size_t before = Full(closed->size(), 26) ? closed->size() - 25 : 0; // the newest are last
            const uint64_t lastSavedID = profile.lastClosedSessionID;
            std::set<uint64_t> usedIDs;
            uint64_t previous = 0;
            for (const auto& item : *closed) {
                if (before && before--) continue;
                Odd([&] {
                    ClosedSession session;
                    session.id = item.at("id").get<uint64_t>();
                    session.time = item.at("time").get<int64_t>();
                    session.tabs = Decode(item.at("tabs"), kMaxWindowTabs, true);
                    DecodeTabStates(item.at("tabs"), session.tabs);
                    for (size_t i = 0; i < session.tabs.size(); ++i) session.tabs[i].closedPlace = DecodePlace(item.at("tabs")[i]);
                    session.index = item.at("index").get<size_t>();
                    session.window = item.at("window").get<bool>();
                    if (session.id <= previous || session.id > lastSavedID || !usedIDs.insert(session.id).second || session.tabs.empty()
                        || (!session.window && session.tabs.size() != 1))
                        throw std::runtime_error("Invalid closed session");
                    if (session.window) {
                        for (size_t i = 0; i < session.tabs.size(); ++i) {
                            const auto& tab = item.at("tabs")[i];
                            if (auto saved = tab.find("closedWindowTabID"); saved != tab.end()) {
                                if (!saved->is_number_unsigned()) throw std::runtime_error("Invalid closed tab identifier");
                                const auto id = saved->get<uint64_t>();
                                if (!id || id > lastSavedID || !usedIDs.insert(id).second)
                                    throw std::runtime_error("Invalid closed tab identifier");
                                session.tabs[i].closedWindowTabID = id;
                            } else if (profile.lastClosedSessionID < UINT64_MAX) {
                                // Older profiles stored the window and its tabs, with one ID for the window.
                                session.tabs[i].closedWindowTabID = ++profile.lastClosedSessionID;
                            }
                        }
                    }
                    previous = session.id;
                    // Tabs closed in one action (#818), stored as a window for the
                    // versions before, which allow 25 sessions.
                    const auto places = item.find("indexes");
                    if (session.window && places != item.end() && places->is_array() && places->size() == session.tabs.size()
                        && std::all_of(item.at("tabs").begin(), item.at("tabs").end(), [](const json& tab) { return tab.contains("closedWindowTabID"); })) {
                        for (size_t i = 0; i < session.tabs.size(); ++i) {
                            ClosedSession one { std::exchange(session.tabs[i].closedWindowTabID, 0), session.time, {}, false,
                                (*places)[i].get<size_t>(), session.id };
                            one.tabs.push_back(std::move(session.tabs[i]));
                            profile.closedSessions.push_back(std::move(one));
                        }
                        return;
                    }
                    profile.closedSessions.push_back(std::move(session));
                });
            }
            LimitClosedTabStates(profile.closedSessions);
        }
        if (auto windows = j.find("windows"); windows != j.end()) {
            if (windows->is_array()) for (const auto& item : *windows) {
                WindowSession window;
                Odd([&] {
                    window.tabs = Decode(item.at("tabs"), kMaxWindowTabs, true);
                    DecodeTabStates(item.at("tabs"), window.tabs);
                    for (size_t i = 0; i < window.tabs.size(); ++i)
                        if (const auto& tab = item.at("tabs")[i]; tab.is_object()) window.tabs[i].byForgetting = tab.value("byForgetting", json()) == true;
                    Odd([&] { window.selected = item.at("selected").get<size_t>(); });
                    if (window.selected >= window.tabs.size()) window.selected = 0;
                    if (auto pinned = item.find("pinned"); pinned != item.end() && pinned->is_number_unsigned())
                        window.pinned = std::min(pinned->get<size_t>(), window.tabs.size());
                    if (auto pins = item.find("pinTargets"); pins != item.end() && pins->is_array())
                        for (const auto& target : *pins) {
                            if (window.pinTargets.size() == window.pinned) break;
                            window.pinTargets.push_back(target.is_string() ? WebActionURL(target.get_ref<const std::string&>()) : "");
                        }
                    // #632, #633: pins' own names and the tabs' last use.
                    if (auto titles = item.find("pinTitles"); titles != item.end() && titles->is_array())
                        for (const auto& title : *titles) {
                            if (window.pinTitles.size() == window.pinned) break;
                            window.pinTitles.push_back(title.is_string() ? title.get<std::string>().substr(0, 1024) : "");
                        }
                    if (auto ids = item.find("pinIDs"); ids != item.end() && ids->is_array())
                        for (const auto& id : *ids) {
                            if (window.pinIDs.size() == window.pinned) break;
                            window.pinIDs.push_back(id.is_string() ? id.get<std::string>().substr(0, 32) : "");
                        }
                    if (auto used = item.find("lastUsed"); used != item.end() && used->is_array())
                        for (const auto& time : *used) {
                            if (window.lastUsed.size() >= window.tabs.size()) break;
                            window.lastUsed.push_back(time.is_number_integer() ? std::max<int64_t>(0, time.get<int64_t>()) : 0);
                        }
                    if (auto containers = item.find("containers"); containers != item.end() && containers->is_array())
                        for (const auto& container : *containers) {
                            if (window.containers.size() >= window.tabs.size()) break;
                            window.containers.push_back(container.is_number_unsigned() ? container.get<uint32_t>() : 0);
                        }
                    if (auto groups = item.find("groups"); groups != item.end() && groups->is_array() && groups->size() <= 512)
                        for (const auto& group : *groups) {
                            WindowSession::TabGroup entry;
                            if (group.is_object()) {
                                if (auto title = group.find("title"); title != group.end() && title->is_string()) entry.title = title->get<std::string>().substr(0, 1024);
                                if (auto color = group.find("color"); color != group.end() && color->is_string()) entry.color = color->get<std::string>().substr(0, 16);
                                if (auto collapsed = group.find("collapsed"); collapsed != group.end() && collapsed->is_boolean()) entry.collapsed = collapsed->get<bool>();
                                if (auto parent = group.find("parent"); parent != group.end() && parent->is_number_unsigned() && *parent <= groups->size()) entry.parent = parent->get<uint32_t>();
                            }
                            window.groups.push_back(std::move(entry));
                        }
                    {
                        // Parents that go round in circles or too deep are dropped.
                        std::vector<groups::Group> nested;
                        for (size_t i = 0; i < window.groups.size(); ++i) nested.push_back({ int64_t(i + 1), window.groups[i].parent, {}, false });
                        if (groups::Repair(nested))
                            for (size_t i = 0; i < nested.size(); ++i) window.groups[i].parent = uint32_t(nested[i].parent);
                    }
                    if (auto folders = item.find("pinFolders"); folders != item.end() && folders->is_array() && folders->size() <= 512)
                        for (const auto& folder : *folders) {
                            WindowSession::PinFolder entry;
                            const auto text = [&](const char* name) {
                                const auto found = folder.is_object() ? folder.find(name) : folder.end();
                                return folder.is_object() && found != folder.end() && found->is_string() ? found->get<std::string>() : std::string();
                            };
                            entry.title = CleanTabName(text("title"));
                            entry.icon = CleanTabIcon(text("icon"));
                            entry.color = text("color").substr(0, 16);
                            window.pinFolders.push_back(std::move(entry));
                        }
                    if (auto folders = item.find("pinFolderOf"); folders != item.end() && folders->is_array())
                        for (const auto& folder : *folders) {
                            if (window.pinFolderOf.size() >= window.pinned) break;
                            const uint32_t index = folder.is_number_unsigned() ? folder.get<uint32_t>() : 0;
                            window.pinFolderOf.push_back(index <= window.pinFolders.size() ? index : 0);
                        }
                    if (auto tabGroups = item.find("tabGroups"); tabGroups != item.end() && tabGroups->is_array())
                        for (const auto& group : *tabGroups) {
                            if (window.tabGroups.size() >= window.tabs.size()) break;
                            const uint32_t index = group.is_number_unsigned() ? group.get<uint32_t>() : 0;
                            window.tabGroups.push_back(index <= window.groups.size() ? index : 0);
                        }
                    if (auto sidebar = item.find("sidebar"); sidebar != item.end() && sidebar->is_string())
                        window.sidebar = sidebar->get<std::string>().substr(0, 256);
                    if (auto spaces = item.find("tabSpaces"); spaces != item.end() && spaces->is_array())
                        for (const auto& space : *spaces) {
                            if (window.tabSpaces.size() >= window.tabs.size()) break;
                            window.tabSpaces.push_back(space.is_string() ? space.get<std::string>().substr(0, kMaxSpaceID) : "");
                        }
                    if (auto space = item.find("space"); space != item.end() && space->is_string()) window.space = space->get<std::string>().substr(0, 32);
                    if (auto compact = item.find("compact"); compact != item.end() && compact->is_boolean()) window.compact = compact->get<bool>();
                    if (auto closed = item.find("closedPins"); closed != item.end() && closed->is_array())
                        for (const auto& id : *closed)
                            if (id.is_string() && window.closedPins.size() < kMaxPins) window.closedPins.push_back(id.get<std::string>().substr(0, 32));
                    if (auto only = item.find("onlyPins"); only != item.end() && only->is_boolean()) window.onlyPins = only->get<bool>();
                    if (auto focus = item.find("focus"); focus != item.end() && focus->is_boolean()) window.focus = focus->get<bool>();
                    if (auto tilings = item.find("tilings"); tilings != item.end() && tilings->is_array() && tilings->size() <= 256)
                        for (const auto& entry : *tilings) {
                            if (!entry.is_object()) continue;
                            WindowSession::Tiling tiling;
                            auto shares = [](const json& list, std::vector<double>& into) {
                                if (!list.is_array() || list.size() > 16) return;
                                for (const auto& share : list) if (share.is_number()) into.push_back(share.get<double>());
                            };
                            std::vector<uint32_t> seen;
                            if (auto lines = entry.find("lines"); lines != entry.end() && lines->is_array() && lines->size() <= 16)
                                for (const auto& line : *lines) {
                                    if (!line.is_array()) continue;
                                    std::vector<uint32_t> tiles;
                                    for (const auto& tab : line) {
                                        if (!tab.is_number_unsigned() || tab.get<size_t>() >= window.tabs.size() || seen.size() >= 16) continue;
                                        const auto index = tab.get<uint32_t>();
                                        if (std::find(seen.begin(), seen.end(), index) != seen.end()) continue;
                                        seen.push_back(index);
                                        tiles.push_back(index);
                                    }
                                    if (!tiles.empty()) tiling.lines.push_back(std::move(tiles));
                                }
                            if (auto columns = entry.find("columns"); columns != entry.end() && columns->is_boolean()) tiling.columns = columns->get<bool>();
                            if (auto arrangement = entry.find("arrangement"); arrangement != entry.end() && arrangement->is_string())
                                tiling.arrangement = arrangement->get<std::string>().substr(0, 32);
                            if (auto lineShares = entry.find("lineShares"); lineShares != entry.end()) shares(*lineShares, tiling.lineShares);
                            if (auto tileShares = entry.find("tileShares"); tileShares != entry.end() && tileShares->is_array() && tileShares->size() <= 16)
                                for (const auto& line : *tileShares) shares(line, tiling.tileShares.emplace_back());
                            auto index = [&](const char* name) {
                                auto found = entry.find(name);
                                if (found == entry.end() || !found->is_number_integer()) return int32_t(-1);
                                const auto value = found->get<int64_t>();
                                return value >= 0 && std::find(seen.begin(), seen.end(), uint32_t(value)) != seen.end() ? int32_t(value) : int32_t(-1);
                            };
                            tiling.leader = index("leader");
                            tiling.follower = index("follower");
                            if (seen.size() >= 2) window.tilings.push_back(std::move(tiling));
                        }
                    if (auto hidden = item.find("hiddenTabs"); hidden != item.end() && hidden->is_array())
                        for (const auto& index : *hidden)
                            if (index.is_number_unsigned() && index.get<size_t>() < window.tabs.size() && window.hiddenTabs.size() < window.tabs.size())
                                window.hiddenTabs.push_back(index.get<uint32_t>());
                    // Extensions' values: at most 1 MiB a tab or window, as the engine allows.
                    if (auto values = item.find("tabValues"); values != item.end() && values->is_array())
                        for (const auto& value : *values) {
                            if (window.tabValues.size() >= window.tabs.size()) break;
                            window.tabValues.push_back(value.is_string() && value.get_ref<const std::string&>().size() <= (1 << 20) ? value.get<std::string>() : std::string());
                        }
                    if (auto values = item.find("windowValues"); values != item.end() && values->is_string() && values->get_ref<const std::string&>().size() <= (1 << 20))
                        window.windowValues = values->get<std::string>();
                    if (auto frame = item.find("frame"); frame != item.end()) {
                        float read[4];
                        if (!frame->is_array() || frame->size() != 4) throw std::runtime_error("Invalid window frame");
                        for (size_t i = 0; i < 4; ++i) read[i] = (*frame)[i].get<float>();
                        std::copy(read, read + 4, window.frame);
                    }
                    if (auto maximized = item.find("maximized"); maximized != item.end() && maximized->is_boolean()) window.maximized = maximized->get<bool>();
                });
                if (!window.tabs.empty()) profile.windows.push_back(std::move(window));
            }
        } else {
            WindowSession window;
            window.tabs = Decode(j.at("tabs"), kMaxWindowTabs, true);
            window.selected = j.at("selected").get<size_t>();
            if (window.selected >= window.tabs.size()) window.selected = 0;
            if (!window.tabs.empty()) profile.windows.push_back(std::move(window));
        }
        const auto pages = Decode(j.at("bookmarks"), kMaxBookmarks);
        // Builds since the folders came keep them in "bookmarkTree"; older
        // ones (which leave it out when they save) only have the flat list.
        if (auto tree = j.find("bookmarkTree"); tree != j.end() && tree->is_object()) {
            BookmarkNode bar, other;
            for (auto pair : {std::pair{"barModified", &bar}, std::pair{"otherModified", &other}})
                if (auto value = tree->find(pair.first); value != tree->end() && value->is_number_integer()
                    && (!value->is_number_unsigned() || value->get<uint64_t>() <= uint64_t(INT64_MAX)))
                    pair.second->modified = std::max(int64_t(0), value->get<int64_t>());
            size_t bookmarks = 0, folders = 0, separators = 0;
            if (auto items = tree->find("bar"); items != tree->end()) DecodeBookmarks(*items, bar, 0, bookmarks, folders, separators);
            if (auto items = tree->find("other"); items != tree->end()) DecodeBookmarks(*items, other, 0, bookmarks, folders, separators);
            int64_t nextID = 0;
            if (auto value = tree->find("nextId"); value != tree->end() && value->is_number_integer() && !value->is_number_unsigned())
                nextID = value->get<int64_t>();
            else if (value != tree->end() && value->is_number_unsigned() && value->get<uint64_t>() < uint64_t(INT64_MAX))
                nextID = int64_t(value->get<uint64_t>());
            profile.bookmarks.Assign(std::move(bar), std::move(other), nextID);
        } else profile.bookmarks.AssignPages(pages);
        profile.history = Decode(j.at("history"), 2000);
        // Up to December 2026 an address was kept with its password.
        const auto clean = [&](std::string& url) {
            auto stored = WithoutUserInfo(url);
            if (stored == url) return;
            url = std::move(stored);
            if (!profile.cleanCopies) profile.cleanCopies = std::make_shared<std::atomic<bool>>(true);
        };
        for (auto& page : profile.history) {
            if (page.title == page.url) clean(page.title);
            clean(page.url);
        }
        // Reading List (#156).
        if (auto list = j.find("readingList"); list != j.end() && list->is_array()) {
            for (const auto& entry : *list) {
                if (!entry.is_object() || profile.readingList.size() >= kMaxReadingListItems) continue;
                ReadingListItem item;
                for (auto [name, field] : { std::pair { "id", &item.id }, std::pair { "url", &item.url },
                        std::pair { "title", &item.title } })
                    if (auto value = entry.find(name); value != entry.end() && value->is_string()) *field = value->get<std::string>();
                for (auto [name, field] : { std::pair { "added", &item.added }, std::pair { "read", &item.read },
                        std::pair { "archived", &item.archived } })
                    if (auto value = entry.find(name); value != entry.end() && value->is_number_integer())
                        *field = std::max(int64_t(0), value->get<int64_t>());
                if (IsReadingListID(item.id) && IsReadingListURL(item.url) && item.title.size() <= 1024
                    && !FindReadingListItem(profile.readingList, item.id))
                    profile.readingList.push_back(std::move(item));
            }
        }
        if (auto home = j.find("homeURL"); home != j.end() && home->is_string() && Storable(home->get_ref<const std::string&>(), {}))
            profile.homeURL = home->get<std::string>();
        if (auto tabs = j.find("verticalTabs"); tabs != j.end() && tabs->is_boolean()) profile.verticalTabs = tabs->get<bool>();
        if (auto collapsed = j.find("verticalTabsCollapsed"); collapsed != j.end() && collapsed->is_boolean())
            profile.verticalTabsCollapsed = collapsed->get<bool>();
        if (Value(j, "sidebarSide", "") == "right") profile.sidebarSide = "right";
        if (auto address = j.find("addressInSidebar"); address != j.end() && address->is_boolean())
            profile.addressInSidebar = address->get<bool>();
        if (auto width = j.find("verticalTabsWidth"); width != j.end() && width->is_number_integer())
            profile.verticalTabsWidth = std::clamp(width->get<int>(), 0, 1000);
        if (auto width = j.find("extensionSidebarWidth"); width != j.end() && width->is_number_integer())
            profile.extensionSidebarWidth = std::clamp(width->get<int>(), 0, 1000);
        if (auto spaces = j.find("spaces"); spaces != j.end() && spaces->is_object() && spaces->size() <= 4 * kMaxSpaces) {
            for (const auto& [id, item] : spaces->items()) {
                if (!item.is_object()) continue;
                Space space;
                if (auto name = item.find("name"); name != item.end() && name->is_string()) space.name = name->get<std::string>().substr(0, 1024);
                if (auto icon = item.find("icon"); icon != item.end() && icon->is_string()) space.icon = icon->get<std::string>().substr(0, 256);
                if (auto color = item.find("color"); color != item.end() && color->is_string()) space.color = color->get<std::string>().substr(0, 16);
                if (auto order = item.find("order"); order != item.end() && order->is_number_integer())
                    space.order = int32_t(std::clamp<int64_t>(order->get<int64_t>(), -1000000, 1000000));
                profile.spaces[id] = std::move(space);
            }
            if (auto themes = j.find("spaceThemes"); themes != j.end() && themes->is_object())
                for (const auto& [id, item] : themes->items())
                    if (auto space = profile.spaces.find(id); space != profile.spaces.end()) space->second.theme = ThemeFromJSON(item);
            if (auto hours = j.find("spaceHours"); hours != j.end() && hours->is_object())
                for (const auto& [id, item] : hours->items())
                    if (item.is_number_integer()) SetSpaceHours(profile.spaces, id, item.get<int>());
            NormalizeSpaces(profile.spaces);
        }
        profile.spaceThemesLost = !j.contains("spaceThemes") || Value(j, "spaceThemesLost", false);
        if (auto containers = j.find("spaceContainers"); containers != j.end() && containers->is_object())
            for (const auto& [id, container] : containers->items())
                if (profile.spaces.contains(id) && container.is_number_unsigned() && container.get<uint64_t>() <= UINT32_MAX)
                    profile.spaceContainers[id] = container.get<uint32_t>();
        if (auto locks = j.find("spaceLocks"); locks != j.end() && locks->is_object()) {
            if (auto ids = locks->find("spaces"); ids != locks->end() && ids->is_array())
                for (const auto& id : *ids)
                    if (id.is_string() && !id.get_ref<const std::string&>().empty() && id.get_ref<const std::string&>().size() <= kMaxSpaceID
                        && profile.spaceLocks.spaces.size() < 4 * kMaxSpaces)
                        profile.spaceLocks.spaces.insert(id.get<std::string>());
            if (auto minutes = locks->find("minutes"); minutes != locks->end() && minutes->is_number_integer())
                profile.spaceLocks.minutes = int(std::clamp<int64_t>(minutes->get<int64_t>(), 0, 24 * 60));
            profile.spaceLocks.withScreen = Value(*locks, "withScreen", true);
        }
        if (auto pins = j.find("pins"); pins != j.end() && pins->is_object()) {
            profile.pins = DecodePins(*pins);
            profile.pinsKept = true;
            profile.pinsJoined = Value(j, "pinsJoined", false);
            if (auto without = j.find("pinsWithoutContainer"); without != j.end() && without->is_object())
                for (const auto& [id, name] : without->items())
                    if (const auto pin = profile.pins.find(id); pin != profile.pins.end() && name.is_string() && name == pin->second.container)
                        profile.pinsWithoutContainer[id] = pin->second.container;
            std::erase_if(profile.windows, [](const auto& window) { return window.onlyPins; });
        }
        if (auto names = j.find("earlierContainerNames"); names != j.end() && names->is_object())
            for (const auto& [name, id] : names->items())
                if (!name.empty() && id.is_number_unsigned() && id.get<uint64_t>() && id.get<uint64_t>() < kUnknownContainer)
                    profile.earlierContainerNames[name] = id.get<uint32_t>();
        if (auto compact = j.find("compactMode"); compact != j.end() && compact->is_boolean()) profile.compactMode = compact->get<bool>();
        if (auto bar = j.find("showBookmarksBar"); bar != j.end() && bar->is_boolean()) profile.showBookmarksBar = bar->get<bool>();
        if (auto vpn = j.find("showVpnButton"); vpn != j.end() && vpn->is_boolean()) profile.showVpnButton = vpn->get<bool>();
        if (auto translation = j.find("translation"); translation != j.end() && translation->is_object())
            profile.translation = TranslationFromJSON(*translation);
        if (auto since = j.find("sinceLastVisit"); since != j.end() && since->is_object())
            profile.sinceLastVisit = SinceLastVisitFromJSON(*since);
        if (auto energy = j.find("energySaver"); energy != j.end() && energy->is_object()) {
            if (auto mode = energy->find("mode"); mode != energy->end() && mode->is_string())
                profile.energySaver = energy::ModeName(energy::ParseMode(mode->get<std::string>()));
            if (auto minutes = energy->find("unloadAfterMinutes"); minutes != energy->end() && minutes->is_number_integer())
                profile.unloadUnusedMinutes = std::clamp(minutes->get<int>(), 0, 7 * 24 * 60);
            if (auto sites = energy->find("keepAwake"); sites != energy->end() && sites->is_array())
                for (const auto& site : *sites) {
                    if (!site.is_string() || profile.keepAwakeSites.size() >= 500) continue;
                    auto host = energy::NormalizeSite(site.get<std::string>());
                    if (!host.empty() && std::find(profile.keepAwakeSites.begin(), profile.keepAwakeSites.end(), host) == profile.keepAwakeSites.end())
                        profile.keepAwakeSites.push_back(std::move(host));
                }
            if (auto warnings = energy->find("busyTabWarnings"); warnings != energy->end() && warnings->is_boolean())
                profile.busyTabWarnings = warnings->get<bool>();
        }
        if (auto fonts = j.find("webFonts"); fonts != j.end() && fonts->is_string()
            && (*fonts == "allow" || *fonts == "third-party"))
            profile.webFonts = *fonts;
        if (auto agent = j.find("userAgent"); agent != j.end() && agent->is_string())
            profile.userAgent = FindUserAgentPreset(agent->get<std::string>()).id;
        if (auto text = j.find("zoomTextOnly"); text != j.end() && text->is_boolean()) profile.zoomTextOnly = text->get<bool>();
        for (auto [name, field] : { std::pair { "caretBrowsing", &profile.caretBrowsing }, std::pair { "reduceMotion", &profile.reduceMotion },
                std::pair { "increaseContrast", &profile.increaseContrast }, std::pair { "unloadWhenMemoryIsLow", &profile.unloadWhenMemoryIsLow },
                std::pair { "freezeHiddenTabs", &profile.freezeHiddenTabs },
                std::pair { "overrideColors", &profile.overrideColors },
                std::pair { "useWebsiteColors", &profile.useWebsiteColors },
                std::pair { "recordDownloadOrigin", &profile.recordDownloadOrigin },
                std::pair { "shiftContextMenu", &profile.shiftContextMenu },
                std::pair { "selectionSearchButton", &profile.selectionSearchButton },
                std::pair { "hideToolbarWhileScrolling", &profile.hideToolbarWhileScrolling },
                std::pair { "pageMinimap", &profile.pageMinimap },
                std::pair { "pullToReload", &profile.pullToReload },
                std::pair { "smallWindowsAbove", &profile.smallWindowsAbove },
                std::pair { "backgroundNotifications", &profile.backgroundNotifications } })
            if (auto value = j.find(name); value != j.end() && value->is_boolean()) *field = value->get<bool>();
        if (auto popUps = j.find("popUps"); popUps != j.end() && popUps->is_string() && (*popUps == "tabs" || *popUps == "windows"))
            profile.popUps = *popUps;
        if (auto hours = j.find("smallWindowHours"); hours != j.end() && hours->is_number_integer())
            profile.smallWindowHours = SmallWindowHours(int(std::clamp<int64_t>(hours->get<int64_t>(), 0, 1000)));
        // Page Tweaks (#637): unusable hosts and values are left out.
        if (auto tweaks = j.find("pageTweaks"); tweaks != j.end() && tweaks->is_object())
            for (const auto& [name, item] : tweaks->items()) {
                if (profile.pageTweaks.size() >= kMaximumPageTweaks) break;
                const auto host = PageTweakHost("https://" + name + "/");
                if (host.empty() || host != name) continue;
                if (auto tweak = PageTweakFromJson(item); tweak && !tweak->Empty()) profile.pageTweaks[host] = std::move(*tweak);
            }
        if (auto looks = j.find("pageTweakLooks"); looks != j.end() && looks->is_object())
            for (const auto& [name, item] : looks->items()) {
                const auto host = PageTweakHost("https://" + name + "/");
                const auto known = profile.pageTweaks.find(host);
                if (host.empty() || host != name || !item.is_object()
                    || (known == profile.pageTweaks.end() && (profile.pageTweaks.size() >= kMaximumPageTweaks || Value(item, "base", false)))) continue;
                auto tweak = known == profile.pageTweaks.end() ? PageTweak() : known->second;
                ReadPageTweakLook(item, tweak);
                if (!tweak.Empty()) profile.pageTweaks[host] = std::move(tweak);
            }
        if (auto look = j.find("readerLook"); look != j.end()) profile.readerLook = ReaderLookFromJson(*look);
        // Keep grants out of the portable pageTweaks records, including
        // when a malformed record tries to supply its own permission.
        if (auto grants = j.find("localPageScripts"); grants != j.end() && grants->is_object())
            for (auto& [host, tweak] : profile.pageTweaks) {
                auto grant = grants->find(host);
                if (!tweak.script.empty() && grant != grants->end() && grant->is_boolean()) {
                    tweak.runScript = true;
                    tweak.runInPrivate = grant->get<bool>();
                }
            }
        if (auto size = j.find("minimumFontSize"); size != j.end() && size->is_number_integer())
            profile.minimumFontSize = std::clamp(size->get<int>(), 0, 72);
        if (auto language = j.find("spellingLanguage"); language != j.end() && language->is_string() && language->get<std::string>().size() < 64)
            profile.spellingLanguage = language->get<std::string>();
        if (auto restore = j.find("restoreSession"); restore != j.end() && restore->is_boolean()) profile.restoreSession = restore->get<bool>();
        if (auto order = j.find("recentTabOrder"); order != j.end() && order->is_boolean()) profile.recentTabOrder = order->get<bool>();
        if (auto unloaded = j.find("startUnloaded"); unloaded != j.end() && unloaded->is_boolean()) profile.startUnloaded = unloaded->get<bool>();
        if (auto pages = j.find("startPages"); pages != j.end() && pages->is_array())
            for (const auto& page : *pages) {
                if (profile.startPages.size() >= kMaxStartPages) break;
                if (page.is_string() && page.get_ref<const std::string&>().size() <= 65536 && !WebActionURL(page.get_ref<const std::string&>()).empty())
                    profile.startPages.push_back(page.get<std::string>());
            }
        if (auto warnings = j.find("closeWarnings"); warnings != j.end() && warnings->is_object()) {
            auto flag = [&](const char* name, bool& into) {
                if (auto value = warnings->find(name); value != warnings->end() && value->is_boolean()) into = value->get<bool>();
            };
            flag("window", profile.closeWarnings.window);
            flag("group", profile.closeWarnings.group);
            flag("downloads", profile.closeWarnings.downloads);
        }
        if (auto block = j.find("blockNotificationRequests"); block != j.end() && block->is_boolean()) profile.blockNotificationRequests = block->get<bool>();
        if (auto muted = j.find("mutedSites"); muted != j.end() && muted->is_array() && muted->size() <= 10000)
            for (const auto& host : *muted)
                if (host.is_string() && !host.get_ref<const std::string&>().empty() && host.get_ref<const std::string&>().size() < 256) profile.mutedSites.insert(host.get<std::string>());
        if (auto rules = j.find("linkRouting"); rules != j.end()) profile.linkRouting = routing::FromJson(*rules);
        {
            const auto part = [&](const char* name) { auto found = j.find(name); return found == j.end() ? json() : *found; };
            profile.liveFolders = live::FromJson(part("liveFolders"), part("feedFolders"), part("liveFolderDrafts"));
        }
        if (auto sent = j.find("sentTabs"); sent != j.end() && sent->is_object()) {
            if (auto done = sent->find("done"); done != sent->end() && done->is_array())
                for (const auto& id : *done)
                    if (id.is_string() && profile.doneSentTabs.size() < kMaxDoneSentTabs) profile.doneSentTabs.push_back(id.get<std::string>());
            if (auto waiting = sent->find("waiting"); waiting != sent->end() && waiting->is_array())
                for (const auto& tab : *waiting) profile.ReceiveSentTab(tab.get<sync::SentTab>());
        }
        if (auto settings = j.find("mouse"); settings != j.end()) profile.mouse = mouse::FromJson(*settings);
        if (auto dark = j.find("darkPages"); dark != j.end()) profile.darkPages = darkpages::FromJson(*dark);
        if (auto sites = j.find("darkPageSites"); sites != j.end()) profile.darkPageSites = darkpages::Verdicts::From(*sites);
        if (auto pip = j.find("autoPictureInPicture"); pip != j.end()) profile.autoPictureInPicture = autopip::FromJson(*pip);
        if (auto saver = j.find("memorySaver"); saver != j.end() && saver->is_string())
            profile.memorySaver = memory::ModeName(memory::ParseMode(saver->get_ref<const std::string&>()));
        if (auto tabs = j.find("tabPreferences"); tabs != j.end() && tabs->is_object()) {
            auto& prefs = profile.tabPreferences;
            auto text = [&](const char* name, std::string& into) {
                if (auto value = tabs->find(name); value != tabs->end() && value->is_string() && value->get_ref<const std::string&>().size() < 16)
                    into = value->get<std::string>();
            };
            auto flag = [&](const char* name, bool& into) {
                if (auto value = tabs->find(name); value != tabs->end() && value->is_boolean()) into = value->get<bool>();
            };
            text("pinnedClose", prefs.pinnedClose);
            text("linkPreviewClick", prefs.linkPreviewClick);
            text("switchToOpen", prefs.switchToOpen);
            flag("unreadBadges", prefs.unreadBadges);
            flag("shareAcrossWindows", prefs.shareAcrossWindows);
            flag("newTabsNextToCurrent", prefs.newTabsNextToCurrent);
            flag("returnToOpener", prefs.returnToOpener);
            flag("hoverCards", prefs.hoverCards);
            flag("switcherCards", prefs.switcherCards);
            prefs.newTabsFirst = Value(j, "newTabsFirst", false);
            prefs.newTabsInGroup = Value(j, "newTabsInGroup", false);
            if (auto hours = tabs->find("closeUnusedHours"); hours != tabs->end() && hours->is_number_integer())
                prefs.closeUnusedHours = std::clamp(hours->get<int>(), 0, 365 * 24);
            if (auto off = tabs->find("unreadBadgesOff"); off != tabs->end() && off->is_array() && off->size() <= 10000)
                for (const auto& host : *off)
                    if (host.is_string() && host.get_ref<const std::string&>().size() < 256) prefs.unreadBadgesOff.insert(host.get<std::string>());
        }
        if (auto never = j.find("neverSuggest"); never != j.end() && never->is_array() && never->size() <= 10000)
            for (const auto& host : *never) if (host.is_string()) profile.NeverSuggest(host.get<std::string>());
        if (auto cleaned = j.find("recentlyCleaned"); cleaned != j.end() && cleaned->is_array())
            profile.recentlyCleaned = Decode(*cleaned, kOlderCleaned);
        if (auto archive = j.find("archivedTabs"); archive != j.end() && archive->is_array())
            profile.recentlyCleaned = DecodeArchive(*archive, std::move(profile.recentlyCleaned), profile.history);
        if (auto containers = j.find("archivedContainers"); containers != j.end()) DecodeArchiveContainers(*containers, profile.recentlyCleaned);
        if (auto save = j.find("savePasswords"); save != j.end() && save->is_boolean()) profile.savePasswords = *save;
        if (auto suggest = j.find("suggestPasswords"); suggest != j.end() && suggest->is_boolean()) profile.suggestPasswords = *suggest;
        if (auto never = j.find("passwordNever"); never != j.end() && never->is_array() && never->size() <= 10000)
            for (const auto& origin : *never) if (origin.is_string()) profile.passwordNever.insert(origin.get<std::string>());
        if (auto fill = j.find("autoFill"); fill != j.end() && fill->is_boolean()) profile.autoFill = *fill;
        if (auto forms = j.find("formHistory"); forms != j.end() && forms->is_boolean()) profile.formHistory = *forms;
        if (auto addresses = j.find("autoFillAddresses"); addresses != j.end() && addresses->is_array() && addresses->size() <= 1000) {
            for (const auto& item : *addresses) {
                if (!item.is_object()) continue;
                AutoFillAddress address;
                if (auto id = item.find("id"); id != item.end() && id->is_string()) address.id = id->get<std::string>();
                for (const auto& [name, field] : AutoFillAddressFields())
                    if (auto value = item.find(name); value != item.end() && value->is_string() && value->get<std::string>().size() <= 1024)
                        address.*field = value->get<std::string>();
                if (auto added = item.find("added"); added != item.end() && added->is_number_integer()) address.added = added->get<int64_t>();
                const bool valid = !address.id.empty() && address.id.size() <= 64
                    && std::all_of(address.id.begin(), address.id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); })
                    && std::none_of(profile.autoFillAddresses.begin(), profile.autoFillAddresses.end(),
                        [&](const AutoFillAddress& other) { return other.id == address.id; });
                if (valid) profile.autoFillAddresses.push_back(std::move(address));
            }
        }
        if (auto spelling = j.find("spellChecking"); spelling != j.end() && spelling->is_boolean()) profile.spellChecking = *spelling;
        if (auto https = j.find("httpsFirst"); https != j.end() && https->is_boolean()) profile.httpsFirst = *https;
        if (auto only = j.find("httpsOnly"); only != j.end() && only->is_boolean()) profile.httpsOnly = *only;
        if (auto hardened = j.find("hardenedEverywhere"); hardened != j.end() && hardened->is_boolean())
            profile.hardenedEverywhere = *hardened;
        if (auto unfamiliar = j.find("hardenUnfamiliar"); unfamiliar != j.end() && unfamiliar->is_boolean())
            profile.hardenUnfamiliar = !profile.hardenedEverywhere && *unfamiliar;
        if (auto preload = j.find("preloadPages"); preload != j.end() && preload->is_boolean()) profile.preloadPages = *preload;
        if (auto devices = j.find("deviceAccess"); devices != j.end() && devices->is_boolean()) profile.deviceAccess = *devices;
        if (auto policy = j.find("webrtcIPPolicy"); policy != j.end() && policy->is_string())
            profile.SetWebRTCIPPolicy(*policy);
        if (auto lock = j.find("vpnNetworkLock"); lock != j.end() && lock->is_boolean()) profile.vpnNetworkLock = *lock;
        if (auto local = j.find("trustLocalAuthorities"); local != j.end() && local->is_boolean()) profile.trustLocalAuthorities = *local;
        if (auto prevent = j.find("preventCrossSiteTracking"); prevent != j.end() && prevent->is_boolean())
            profile.preventCrossSiteTracking = *prevent;
        if (auto sites = j.find("crossSiteCookieSites"); sites != j.end() && sites->is_array() && sites->size() <= 10000)
            for (const auto& site : *sites)
                if (site.is_string())
                    if (auto host = CrossSiteCookieSite(site.get<std::string>()); !host.empty()) profile.crossSiteCookieSites.insert(host);
        if (auto blocking = j.find("contentBlocking"); blocking != j.end() && blocking->is_string()
            && (*blocking == "off" || *blocking == "standard" || *blocking == "aggressive"))
            profile.contentBlocking = *blocking;
        if (auto sites = j.find("contentBlockingOff"); sites != j.end() && sites->is_array() && sites->size() <= 10000)
            for (const auto& site : *sites)
                if (site.is_string())
                    if (auto host = CrossSiteCookieSite(site.get<std::string>()); !host.empty()) profile.contentBlockingOff.insert(host);
        if (auto shown = j.find("contentBlockingNoticeShown"); shown != j.end() && shown->is_boolean())
            profile.contentBlockingNoticeShown = *shown;
        if (auto protection = j.find("fingerprintingProtection"); protection != j.end() && protection->is_boolean())
            profile.fingerprintingProtection = *protection;
        if (auto blend = j.find("fingerprintingBlendIn"); blend != j.end() && blend->is_boolean())
            profile.fingerprintingBlendIn = *blend;
        if (auto lookup = j.find("vpnTimeZoneLookup"); lookup != j.end() && lookup->is_boolean())
            profile.vpnTimeZoneLookup = *lookup;
        if (auto sites = j.find("fingerprintingOff"); sites != j.end() && sites->is_array() && sites->size() <= 10000)
            for (const auto& site : *sites)
                if (site.is_string())
                    if (auto host = CrossSiteCookieSite(site.get<std::string>()); !host.empty()) profile.fingerprintingOff.insert(host);
        if (auto shown = j.find("showPrivacyStats"); shown != j.end() && shown->is_boolean())
            profile.showPrivacyStats = *shown;
        // #324, #326, #328.
        for (auto [key, field] : { std::pair { "removeTrackingParameters", &profile.removeTrackingParameters },
                 std::pair { "skipTrackingRedirects", &profile.skipTrackingRedirects }, std::pair { "skipAMP", &profile.skipAMP },
                 std::pair { "forgetBounceTrackers", &profile.forgetBounceTrackers },
                 std::pair { "forgetSitesOnClose", &profile.forgetSitesOnClose },
                 std::pair { "clearFormsOnQuit", &profile.clearFormsOnQuit } })
            if (auto value = j.find(key); value != j.end() && value->is_boolean()) *field = value->get<bool>();
        if (auto lock = j.find("lockPrivateWindows"); lock != j.end() && lock->is_number_integer())
            profile.lockPrivateWindowsMinutes = std::clamp(lock->get<int>(), 0, 24 * 60);
        if (auto saver = j.find("lockPrivateWindowsOnScreenSaver"); saver != j.end() && saver->is_boolean())
            profile.lockPrivateWindowsOnScreenSaver = saver->get<bool>();
        if (auto close = j.find("closePrivateWindows"); close != j.end() && close->is_number_integer())
            profile.closePrivateWindowsMinutes = std::clamp(close->get<int>(), 0, 7 * 24 * 60);
        if (auto clear = j.find("clearOnQuit"); clear != j.end() && clear->is_array())
            for (const auto& item : *clear)
                if (item.is_string() && (item == "history" || item == "cache" || item == "cookies" || item == "downloads"))
                    profile.clearOnQuit.insert(item.get<std::string>());
#ifdef __HAIKU__
        // There the history took them along until they had a choice of their own.
        if (!j.contains("clearFormsOnQuit")) profile.clearFormsOnQuit = profile.clearOnQuit.contains("history");
#endif
        // #325, #327, #329, #338.
        if (auto network = j.find("network"); network != j.end() && network->is_object())
            profile.network = network::FromJSON(*network);
        if (auto proxies = j.find("containerProxies"); proxies != j.end() && proxies->is_object() && proxies->size() <= 1000)
            for (const auto& [name, item] : proxies->items()) {
                const auto identifier = std::strtoul(name.c_str(), nullptr, 10);
                if (!identifier || !item.is_object()) continue;
                profile.containerProxies[static_cast<uint32_t>(identifier)] = network::FromJSON(nlohmann::json { { "proxy", item } }).proxy;
            }
        if (auto proxy = j.find("privateProxy"); proxy != j.end() && proxy->is_object())
            profile.privateProxy = network::FromJSON(nlohmann::json { { "proxy", *proxy } }).proxy;
        // Containers the browser manages (#634, #635).
        if (auto rules = j.find("containerRules"); rules != j.end() && rules->is_array() && rules->size() <= 10000)
            for (const auto& item : *rules) {
                if (!item.is_object() || !item.contains("container") || !item["container"].is_number_unsigned()
                    || !item.contains("host") || !item["host"].is_string()) continue;
                const auto container = item["container"].get<uint64_t>();
                std::string name;
                if (auto found = item.find("name"); found != item.end() && found->is_string()
                    && found->get_ref<const std::string&>().size() <= kMaxContainerNameLength) name = found->get<std::string>();
                const auto host = ContainerRuleHost(item["host"].get_ref<const std::string&>());
                // One without a container waits for a container of its name (#683).
                if (host.empty() || container > UINT32_MAX || (!container && name.empty())) continue;
                std::erase_if(profile.containerRules, [&](const ContainerRule& rule) { return rule.host == host; });
                profile.containerRules.push_back({ host, static_cast<uint32_t>(container), std::move(name) });
            }
        if (auto sources = j.find("spaceContainerSources"); sources != j.end() && sources->is_object()) {
            SpaceContainerSources choices;
            for (const auto& [id, source] : sources->items())
                if (profile.spaces.contains(id) && source.is_string() && source.get_ref<const std::string&>().size() <= kMaxSpaceID)
                    choices[id] = source.get<std::string>();
            profile.spaceContainerSources = ValidSpaceContainerSources(profile.spaces, profile.spaceContainers, choices);
        }
        if (auto temporary = j.find("temporaryContainers"); temporary != j.end() && temporary->is_array() && temporary->size() <= 1000)
            for (const auto& item : *temporary)
                if (item.is_number_unsigned() && item.get<uint64_t>() && item.get<uint64_t>() <= UINT32_MAX)
                    profile.temporaryContainers.push_back(item.get<uint32_t>());
        if (auto newTabs = j.find("newTabContainer"); newTabs != j.end() && newTabs->is_number_integer()
            && newTabs->get<int64_t>() >= kNewTabsTemporary && newTabs->get<int64_t>() <= int64_t(UINT32_MAX))
            profile.newTabContainer = newTabs->get<int64_t>();
        // The shield panel's choices (#319). Unusable sites and values, and
        // fields a newer Summit may add, are left out rather than failing
        // the profile.
        if (auto shields = j.find("siteShields"); shields != j.end() && shields->is_object() && shields->size() <= 10000)
            for (const auto& [name, item] : shields->items()) {
                const auto site = CrossSiteCookieSite(name);
                if (site.empty() || !item.is_object()) continue;
                SiteShields entry;
                for (auto [key, field] : { std::pair { "off", &entry.off }, std::pair { "scriptsOff", &entry.scriptsOff },
                        std::pair { "httpsOnly", &entry.httpsOnly }, std::pair { "cookieNoticesShown", &entry.cookieNoticesShown },
                        std::pair { "linkTrackingKept", &entry.linkTrackingKept }, std::pair { "forgetOnClose", &entry.forgetOnClose },
                        std::pair { "keepSignedIn", &entry.keepSignedIn }, std::pair { "hardened", &entry.hardened },
                        std::pair { "hardenedOff", &entry.hardenedOff }, std::pair { "httpsOnlyOff", &entry.httpsOnlyOff } })
                    if (auto value = item.find(key); value != item.end() && value->is_boolean()) *field = value->get<bool>();
                if (auto blocking = item.find("blocking"); blocking != item.end() && blocking->is_string()
                    && (*blocking == "standard" || *blocking == "aggressive"))
                    entry.blocking = *blocking;
                if (auto agent = item.find("userAgent"); agent != item.end() && agent->is_string() && SiteUserAgent(agent->get<std::string>()))
                    entry.userAgent = *agent;
                if (auto fonts = item.find("webFonts"); fonts != item.end() && fonts->is_string()
                    && (*fonts == "allow" || *fonts == "third-party"))
                    entry.webFonts = *fonts;
                if (auto reader = item.find("readerAlways"); reader != item.end() && reader->is_boolean()) entry.readerAlways = *reader;
                if (auto compatibility = item.find("compatibility"); compatibility != item.end() && compatibility->is_boolean())
                    entry.compatibility = *compatibility;
                if (!entry.empty()) profile.siteShields[site] = std::move(entry);
            }
        if (auto apps = j.find("webApps"); apps != j.end() && apps->is_array() && apps->size() <= 500) {
            for (const auto& item : *apps) {
                if (!item.is_object()) continue;
                WebApp app { Value(item, "id", ""), Value(item, "name", ""), Value(item, "startURL", ""),
                    Value(item, "scope", ""), Value(item, "launcher", "") };
                if (auto focus = item.find("focusMode"); focus != item.end() && focus->is_boolean()) app.focusMode = focus->get<bool>();
                const bool valid = !app.id.empty() && app.id.size() <= 64
                    && std::all_of(app.id.begin(), app.id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); })
                    && (app.startURL.rfind("https://", 0) == 0 || app.startURL.rfind("http://", 0) == 0);
                if (valid && !profile.FindWebApp(app.id)) profile.webApps.push_back(std::move(app));
            }
        }
        if (auto autoplay = j.find("autoplay"); autoplay != j.end() && autoplay->is_string()) {
            const auto value = autoplay->get<std::string>();
            if (value == "allow" || value == "block-audio" || value == "block") profile.autoplay = value;
        }
        if (auto style = j.find("interfaceStyle"); style != j.end() && style->is_string()) {
            profile.interfaceStyle = style->get<std::string>();
            if (profile.interfaceStyle != "haiku" && profile.interfaceStyle != "safari") profile.interfaceStyle = "haiku";
        }
        // The user's own engines (#721): unusable ones are left out. As many as
        // sync can bring from several devices (SyncRecords.cpp), since one that
        // is left out here is one the next sync deletes everywhere.
        if (auto own = j.find("customEngines"); own != j.end() && own->is_object())
            for (const auto& [id, item] : own->items()) {
                if (profile.customEngines.size() >= 10000) break;
                if (!IsCustomEngineID(id) || !item.is_object()) continue;
                const auto text = [&](const char* name) {
                    const auto value = item.find(name);
                    return value != item.end() && value->is_string() ? value->get<std::string>() : std::string();
                };
                CustomEngine engine{id, text("name"), text("keyword"), text("address"), text("suggestions")};
                // Two devices may have given two engines one keyword: both stay.
                if (CheckCustomEngine(engine).empty()) profile.customEngines[id] = std::move(engine);
            }
        const auto usable = [&](const std::string& id) {
            if (IsCustomEngineID(id)) return profile.customEngines.contains(id);
            const auto known = SearchEngines();
            return !id.starts_with("extension:") && std::any_of(known.begin(), known.end(), [&](const auto& engine) { return engine.id == id; });
        };
        const auto fallback = Value(j, "searchEngineFallback", std::string("duckduckgo"));
        if (usable(fallback)) profile.searchEngineFallback = fallback;
        if (auto engine = j.find("searchEngine"); engine != j.end() && engine->is_string()) {
            const auto id = engine->get<std::string>();
            if ((id.starts_with("extension:") && id.size() <= 512) || usable(id)) profile.searchEngine = id;
            // One of the user's own that is gone (removed on another device).
            else if (id.starts_with("custom:")) profile.searchEngine = profile.searchEngineFallback;
        }
        if (auto engine = j.find("privateSearchEngine"); engine != j.end() && engine->is_string()) {
            const auto id = engine->get<std::string>();
            if (usable(id)) profile.privateSearchEngine = id;
        }
        if (auto first = j.find("openTabFirst"); first != j.end() && first->is_boolean()) profile.openTabFirst = first->get<bool>();
        if (auto folder = j.find("downloadFolder"); folder != j.end() && folder->is_string() && folder->get_ref<const std::string&>().size() <= 4096)
            profile.downloadFolder = folder->get<std::string>();
        if (auto ask = j.find("askAfterCrash"); ask != j.end() && ask->is_boolean()) profile.askAfterCrash = ask->get<bool>();
        if (auto ask = j.find("askDownloadPlace"); ask != j.end() && ask->is_boolean()) profile.askDownloadPlace = ask->get<bool>();
        if (auto ask = j.find("searchSuggestions"); ask != j.end() && ask->is_boolean()) profile.searchSuggestions = ask->get<bool>();
        if (auto led = j.find("typedRedirects"); led != j.end() && led->is_array())
            for (const auto& item : *led) {
                if (profile.typedRedirects.size() >= kMaxTypedRedirects) break;
                if (!item.is_object()) continue;
                TypedRedirect redirect;
                const auto text = [&](const char* name, std::string& to) {
                    if (auto value = item.find(name); value != item.end() && value->is_string()) to = value->get<std::string>();
                };
                text("url", redirect.url);
                text("target", redirect.target);
                text("title", redirect.title);
                clean(redirect.url);
                clean(redirect.target);
                if (auto visits = item.find("visits"); visits != item.end() && visits->is_number_integer())
                    redirect.visits = static_cast<int>(std::clamp<int64_t>(visits->get<int64_t>(), 1, 1000000));
                if (auto time = item.find("visited"); time != item.end() && time->is_number_integer()) redirect.visited = time->get<int64_t>();
                if (auto exact = item.find("exact"); exact != item.end() && exact->is_boolean()) redirect.exact = exact->get<bool>();
                if (redirect.url.size() <= 8192 && redirect.target.size() <= 8192 && LeavesSite(redirect.url, redirect.target))
                    profile.typedRedirects.push_back(std::move(redirect));
            }
        profile.bangs = Value(j, "bangs", true);
        profile.bangsAI = Value(j, "bangsAI", true);
        if (auto picks = j.find("commandPicks"); picks != j.end() && picks->is_object() && picks->size() <= 512)
            for (const auto& [command, prefixes] : picks->items()) {
                if (command.empty() || command.size() > 64 || !prefixes.is_object()) continue;
                for (const auto& [prefix, pick] : prefixes.items()) {
                    if (prefix.empty() || prefix.size() > 24 || !pick.is_array() || pick.size() != 2
                        || !pick[0].is_number() || !pick[1].is_number_integer()) continue;
                    profile.commandPicks[command][prefix] = {pick[0].get<double>(), pick[1].get<int64_t>()};
                }
            }
        if (auto keyed = j.find("shortcuts"); keyed != j.end() && keyed->is_object()) {
            for (const char* part : { "keys", "policies" }) {
                auto values = keyed->find(part);
                if (values == keyed->end() || !values->is_object() || values->size() > 256) continue;
                auto& into = std::string_view(part) == "keys" ? profile.shortcuts.keys : profile.shortcuts.policies;
                for (const auto& [id, value] : values->items())
                    if (value.is_string() && id.size() <= 64) into[id] = value.get<std::string>();
            }
            shortcuts::Sanitize(profile.shortcuts);
        }
        // What an older version left out of the shortcuts and the mouse's
        // settings, unless it used the gesture or button for something else.
        if (auto added = j.find("addedCommands"); added != j.end() && added->is_object()) {
            const auto take = [&](const char* part, std::map<std::string, std::string>& into, bool byCommand) {
                const auto values = added->find(part);
                if (values == added->end() || !values->is_object() || values->size() > 256) return;
                for (const auto& [name, value] : values->items())
                    if (value.is_string() && commands::AddedIn2027(byCommand ? name : value.get_ref<const std::string&>()))
                        into.emplace(name, value.get<std::string>());
            };
            take("keys", profile.shortcuts.keys, true);
            take("policies", profile.shortcuts.policies, true);
            shortcuts::Sanitize(profile.shortcuts);
            auto mouse = mouse::ToJson(profile.mouse);
            auto strokes = profile.mouse.strokes, buttons = profile.mouse.buttons;
            take("strokes", strokes, false);
            take("buttons", buttons, false);
            mouse["strokes"] = strokes;
            mouse["buttons"] = buttons;
            profile.mouse = mouse::FromJson(mouse);
        }
        if (auto zoom = j.find("siteZoom"); zoom != j.end() && zoom->is_object()) {
            for (const auto& [site, value] : zoom->items()) {
                if (Full(profile.siteZoom.size(), 5000)) break;
                if (!value.is_number()) continue;
                const double factor = value.get<double>();
                // Unusable entries are dropped rather than failing the profile.
                if (site.empty() || site.size() > 255 || !(factor >= kMinimumZoom && factor <= kMaximumZoom)) continue;
                profile.siteZoom[site] = factor;
            }
        }
        if (auto areas = j.find("extensionActionAreas"); areas != j.end() && areas->is_object())
            for (const auto& [id, area] : areas->items())
                if (area.is_string()) profile.RememberExtensionActionArea(id, area.get_ref<const std::string&>());
        if (auto unpinned = j.find("unpinnedExtensions"); unpinned != j.end() && unpinned->is_array()) {
            for (const auto& identifier : *unpinned) {
                if (Full(profile.unpinnedExtensions.size(), 1000)) break;
                if (!identifier.is_string()) continue;
                const auto text = identifier.get<std::string>();
                if (!text.empty() && text.size() <= 255) profile.unpinnedExtensions.insert(text);
            }
        }
        if (auto permissions = j.find("sitePermissions"); permissions != j.end() && permissions->is_object()) {
            for (const auto& [permission, origins] : permissions->items()) {
                if (!origins.is_object()) continue;
                size_t count = 0;
                // Unusable entries are dropped rather than failing the profile.
                for (const auto& [origin, allowed] : origins.items()) {
                    if (Full(count++, 10000)) break;
                    if (allowed.is_boolean()) profile.SetSitePermission(permission, origin, allowed.get<bool>());
                    // A timed answer (#344): dropped once its time is up,
                    // also when that was while Summit was not running.
                    else if (allowed.is_object() && allowed.contains("allowed") && allowed["allowed"].is_boolean()
                        && allowed.contains("until") && allowed["until"].is_number_integer()) {
                        const int64_t until = allowed["until"].get<int64_t>();
                        if (until > static_cast<int64_t>(std::time(nullptr)))
                            profile.SetSitePermission(permission, origin, allowed["allowed"].get<bool>(), until);
                    }
                }
            }
        }
        if (auto mcp = j.find("mcp"); mcp != j.end() && mcp->is_object()) {
            // Unusable values keep their defaults rather than failing the profile.
            if (auto enabled = mcp->find("enabled"); enabled != mcp->end() && enabled->is_boolean()) profile.mcpEnabled = *enabled;
            if (auto port = mcp->find("port"); port != mcp->end() && port->is_number_integer() && *port > 0 && *port < 65536)
                profile.mcpPort = *port;
            // "network" (#488): the old "localOnly" was saved false by
            // default, so every profile starts again on this computer only.
            if (auto network = mcp->find("network"); network != mcp->end() && network->is_boolean()) profile.mcpLocalOnly = !*network;
            if (auto inPrivate = mcp->find("privateWindows"); inPrivate != mcp->end() && inPrivate->is_boolean())
                profile.mcpPrivateWindows = *inPrivate;
            if (auto automation = mcp->find("automation"); automation != mcp->end() && automation->is_boolean())
                profile.automationAllowed = *automation;
            if (auto token = mcp->find("token"); token != mcp->end() && token->is_string() && token->get<std::string>().size() <= 256)
                profile.mcpToken = *token;
            auto ask = mcp->find("askClients");
            profile.mcpAskClients = ask != mcp->end() && ask->is_boolean() && ask->get<bool>();
            if (auto approved = mcp->find("approvedClients"); approved != mcp->end() && approved->is_array() && approved->size() <= 64)
                for (const auto& client : *approved)
                    if (client.is_string() && client.get<std::string>().size() <= 200) profile.mcpApprovedClients.insert(client.get<std::string>());
        } else profile.mcpAskClients = false;
        if (auto extensions = j.find("extensions"); extensions != j.end() && extensions->is_object())
            if (auto developer = extensions->find("developerMode"); developer != extensions->end() && developer->is_boolean())
                profile.extensionDeveloperMode = *developer;
        if (auto updates = j.find("updates"); updates != j.end() && updates->is_object()) {
            if (auto check = updates->find("check"); check != updates->end() && check->is_boolean()) profile.checkForUpdates = *check;
            if (auto last = updates->find("lastCheck"); last != updates->end() && last->is_number_integer() && *last >= 0)
                profile.lastUpdateCheck = *last;
        }
        profile.services.acceptedSchema = 1;
        if (auto done = j.find("setupDone"); done != j.end() && done->is_boolean()) profile.setupDone = *done;
        else profile.setupDone = true;
        if (auto off = j.find("h264NoticeOff"); off != j.end() && off->is_boolean()) profile.h264NoticeOff = *off;
        if (auto help = j.find("videoHelp"); help != j.end() && help->is_boolean()) profile.videoHelp = *help;
        if (auto services = j.find("services"); services != j.end() && services->is_object()) {
            if (auto enabled = services->find("enabled"); enabled != services->end() && enabled->is_boolean())
                profile.services.enabled = *enabled;
            if (auto accepted = services->find("acceptedSchema"); accepted != services->end() && accepted->is_number_integer()
                && *accepted >= 0 && *accepted <= 1000)
                profile.services.acceptedSchema = *accepted;
            if (auto off = services->find("off"); off != services->end() && off->is_array())
                for (const auto& id : *off)
                    if (id.is_string() && FindOwnConnection(id.get<std::string>()))
                        profile.services.off.insert(id.get<std::string>());
        }
        if (auto handlers = j.find("protocolHandlers"); handlers != j.end() && handlers->is_object() && handlers->size() <= 1000) {
            for (const auto& [scheme, item] : handlers->items()) {
                if (!item.is_object()) continue;
                auto kind = item.find("kind"), target = item.find("target"), origin = item.find("origin");
                if (kind == item.end() || target == item.end() || origin == item.end()
                    || !kind->is_string() || !target->is_string() || !origin->is_string()) continue;
                profile.SetProtocolHandler(scheme, {kind->get<std::string>(), target->get<std::string>(), origin->get<std::string>()});
            }
        }
        if (auto denied = j.find("declinedProtocolHandlers"); denied != j.end() && denied->is_object() && denied->size() <= 1000) {
            for (const auto& [scheme, targets] : denied->items()) {
                if (!IsWebHandlerScheme(scheme) || !targets.is_array() || targets.size() > 100) continue;
                for (const auto& target : targets) {
                    if (!target.is_string()) continue;
                    const auto url = target.get<std::string>();
                    if (ValidProtocolHandler(scheme, {"web", url, ProtocolOrigin(url)}))
                        profile.declinedProtocolHandlers[scheme].insert(url);
                }
            }
        }
        if (auto external = j.find("externalApplications"); external != j.end() && external->is_object() && external->size() <= 1000) {
            for (const auto& [scheme, origins] : external->items()) {
                if (!origins.is_array() || origins.size() > 1000) continue;
                for (const auto& origin : origins)
                    if (origin.is_string()) profile.AllowExternalApplication(scheme, origin.get<std::string>(), true);
            }
        }
        if (auto trusted = j.find("trustedCertificates"); trusted != j.end() && trusted->is_array()) {
            for (const auto& item : *trusted) {
                if (Full(profile.trustedCertificates.size(), 1000)) break;
                Odd([&] {
                    TrustedCertificate certificate;
                    certificate.host = item.at("host").get<std::string>();
                    certificate.sha256 = item.at("sha256").get<std::string>();
                    if (auto subject = item.find("subject"); subject != item.end()) certificate.subject = subject->get<std::string>();
                    if (auto added = item.find("added"); added != item.end()) certificate.added = added->get<int64_t>();
                    // Unusable entries are dropped rather than failing the profile.
                    const bool hex = certificate.sha256.size() == 64
                        && certificate.sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
                    if (certificate.host.empty() || certificate.host.size() > 255 || !hex || certificate.subject.size() > 1024)
                        return;
                    profile.TrustCertificate(certificate);
                });
            }
        }
    } catch (const std::exception& e) { error = e.what(); return {}; }
    profile.leftOut = leftOutNow;
    return profile;
}

const std::vector<std::pair<const char*, std::string AutoFillAddress::*>>& AutoFillAddressFields()
{
    static const std::vector<std::pair<const char*, std::string AutoFillAddress::*>> fields = {
        {"givenName", &AutoFillAddress::givenName}, {"familyName", &AutoFillAddress::familyName},
        {"organization", &AutoFillAddress::organization}, {"street", &AutoFillAddress::street},
        {"city", &AutoFillAddress::city}, {"region", &AutoFillAddress::region}, {"postalCode", &AutoFillAddress::postalCode},
        {"country", &AutoFillAddress::country}, {"email", &AutoFillAddress::email}, {"tel", &AutoFillAddress::tel}};
    return fields;
}

const WebApp* Profile::FindWebApp(const std::string& id) const
{
    for (const auto& app : webApps) if (app.id == id) return &app;
    return nullptr;
}

const std::vector<std::string>& SitePermissionNames()
{
    static const std::vector<std::string> names = {"notifications", "geolocation", "camera", "microphone", "popups", "autoplay",
        "storage-access", "local-network", "loopback-network", "protected-media"};
    return names;
}

namespace {
// A host name or address as WebKit writes sites: lower case letters, digits,
// dots and hyphens, or an IPv6 address in brackets.
bool HostName(std::string_view host)
{
    if (host.empty() || host.size() > 253) return false;
    if (host.front() == '[') return host.size() > 2 && host.back() == ']'
        && host.find_first_not_of("0123456789abcdef:.", 1) == host.size() - 1;
    return host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-_") == std::string_view::npos
        && host.front() != '.' && host.back() != '.' && host.find("..") == std::string_view::npos;
}
}

static std::string SiteHost(const std::string& input, bool foldWWW)
{
    std::string text = input;
    text.erase(0, text.find_first_not_of(" \t\r\n"));
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    if (const size_t scheme = text.find("://"); scheme != std::string::npos) text.erase(0, scheme + 3);
    text = text.substr(0, text.find_first_of("/?#"));
    if (const size_t user = text.rfind('@'); user != std::string::npos) text.erase(0, user + 1);
    // A port does not make another site.
    if (!text.empty() && text.front() != '[') text = text.substr(0, text.find(':'));
    else if (const size_t close = text.find(']'); close != std::string::npos) text.erase(close + 1);
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    // "example.com." names the same host: a site's choices go for both.
    if (foldWWW) text.erase(text.find_last_not_of('.') + 1);
    if (foldWWW && text.rfind("www.", 0) == 0 && text.size() > 4) text.erase(0, 4);
    return HostName(text) ? text : std::string();
}

std::string CrossSiteCookieSite(const std::string& input)
{
    return SiteHost(input, true);
}

static std::string FamiliarityHost(const std::string& url)
{
    // Only recorded web addresses. Keep www and reject ambiguous imported
    // URLs. A bookmark for one host must never relax another host's policy.
    if ((!url.starts_with("https://") && !url.starts_with("http://")) || url.find('\\') != std::string::npos)
        return {};
    return SiteHost(url, false);
}

std::set<std::string> Profile::FamiliarHosts() const
{
    std::set<std::string> familiar;
    if (!hardenUnfamiliar || hardenedEverywhere) return familiar;
    for (const auto& bookmark : bookmarks.Pages()) {
        if (auto host = FamiliarityHost(bookmark.url); !host.empty())
            familiar.insert(std::move(host));
    }
    // Distinct UTC days across all URLs on the same host. Work directly
    // from the retained records so deleting visits also revokes familiarity.
    std::map<std::string, int64_t> firstDay;
    for (const auto& page : history) {
        auto host = FamiliarityHost(page.url);
        if (host.empty() || familiar.contains(host) || !HistoryVisitCount(page)) continue;
        auto seen = [&](int64_t seconds) {
            if (seconds <= 0) return false;
            const auto day = seconds / 86400;
            auto [first, inserted] = firstDay.emplace(host, day);
            return !inserted && first->second != day;
        };
        if (page.visitTimes.empty()) {
            if (seen(page.visited) || std::any_of(page.earlier.begin(), page.earlier.end(), seen))
                familiar.insert(host);
            continue;
        }
        // Unknown transitions include normal Summit visits. Skip known
        // embeds, redirects, downloads, frames and reloads (Firefox 4–9).
        auto transition = page.visitTransitions.begin();
        for (auto time : page.visitTimes) {
            while (transition != page.visitTransitions.end() && transition->first > time) ++transition;
            if (transition != page.visitTransitions.end() && transition->first == time && transition->second >= 4) continue;
            if (seen(time / 1000000)) {
                familiar.insert(host);
                break;
            }
        }
    }
    return familiar;
}

Profile::Hardening Profile::HardeningFor(const std::string& url, const std::set<std::string>* familiar) const
{
    // The shield edits the normalized site. Its inherited setting includes
    // any explicit parent choice, ahead of exact-host familiarity (#517).
    const auto site = CrossSiteCookieSite(url);
    bool inherited = hardenedEverywhere || hardenUnfamiliar;
    bool unfamiliar = false;
    std::string parent = site;
    for (;;) {
        const auto dot = parent.find('.');
        if (dot == std::string::npos) {
            if (hardenUnfamiliar && !hardenedEverywhere) {
                const auto host = FamiliarityHost(url);
                inherited = unfamiliar = !(familiar ? familiar->contains(host) : FamiliarHosts().contains(host));
            }
            break;
        }
        parent.erase(0, dot + 1);
        auto it = siteShields.find(parent);
        if (it != siteShields.end() && (it->second.hardened || it->second.hardenedOff)) {
            inherited = it->second.hardened;
            break;
        }
    }
    auto it = siteShields.find(site);
    if (it != siteShields.end() && (it->second.hardened || it->second.hardenedOff))
        return { it->second.hardened, inherited, false };
    return { inherited, inherited, unfamiliar };
}

bool StorageAccessPair(const std::string& text)
{
    const size_t space = text.find(' ');
    return space != std::string::npos && text.size() <= 300
        && HostName(std::string_view(text).substr(0, space)) && HostName(std::string_view(text).substr(space + 1));
}

bool ApplyShieldChange(SiteShieldChoices& choices, const std::string& permission, int32_t state)
{
    auto& shields = choices.shields;
    if (permission == "shields") shields.off = state == 0;
    else if (permission == "content-blocker") {
        // Off is a level too: a site has one of them.
        choices.blockerOff = state == 0;
        shields.blocking = state == 1 ? "standard" : state == 2 ? "aggressive" : "";
    } else if (permission == "cross-site-cookies") choices.crossSiteCookies = state > 0;
    else if (permission == "fingerprinting") choices.fingerprintingOff = state == 0;
    else if (permission == "javascript") shields.scriptsOff = state == 0;
    else if (permission == "https-only") {
        shields.httpsOnly = state > 0;
        shields.httpsOnlyOff = state == 0;
    }
    else if (permission == "hardened") {
        shields.hardened = state > 0;
        shields.hardenedOff = state == 0;
    }
    else if (permission == "cookie-notices") shields.cookieNoticesShown = state == 0;
    else if (permission == "link-tracking") shields.linkTrackingKept = state == 0;
    else if (permission == "forget-on-close") {
        shields.forgetOnClose = state > 0;
        shields.keepSignedIn = state == 0;
    }
    // #639: the user agent and web fonts by the index of their choice
    // (SiteUserAgentChoices(), WebFontChoices(); -1 the default).
    else if (permission == "user-agent") {
        const auto& agents = SiteUserAgentChoices();
        shields.userAgent = state > 0 && size_t(state) < agents.size() ? agents[state].id : "";
    } else if (permission == "web-fonts") {
        const auto& fonts = WebFontChoices();
        shields.webFonts = state >= 0 && size_t(state) < fonts.size() ? fonts[state].id : "";
    } else if (permission == "reader") shields.readerAlways = state > 0;
    else if (permission == "compatibility") shields.compatibility = state > 0;
    else if (permission == "forget") choices = { };
    else return false;
    return true;
}

const std::vector<SiteChoice>& SiteUserAgentChoices()
{
    static const std::vector<SiteChoice> choices {
        {"", "Default"}, {"safari", "Safari"}, {"chrome", "Chrome"}, {"firefox", "Firefox"}, {"mobile", "Mobile (Chrome on Android)"} };
    return choices;
}

const char* SiteUserAgent(std::string_view choice)
{
    if (choice == "safari") return FindUserAgentPreset("safari-macos").agent;
    if (choice == "chrome") return FindUserAgentPreset("chrome-windows").agent;
    if (choice == "firefox") return FindUserAgentPreset("firefox-windows").agent;
    if (choice == "mobile") return MobileUserAgent();
    return nullptr;
}

const std::vector<SiteChoice>& WebFontChoices()
{
    static const std::vector<SiteChoice> choices {
        {"allow", "Allow"}, {"third-party", "Block other sites' fonts"} };
    return choices;
}

std::map<std::string, std::string> Profile::WebFontSites() const
{
    std::map<std::string, std::string> sites;
    for (const auto& [site, entry] : siteShields)
        if (!entry.WebFontsChoice().empty()) sites[site] = entry.WebFontsChoice();
    return sites;
}

std::string Profile::WebFontsFor(const std::string& site) const
{
    if (auto found = siteShields.find(site); found != siteShields.end() && !found->second.WebFontsChoice().empty())
        return found->second.WebFontsChoice();
    return webFonts;
}

std::set<std::string> Profile::CompatibilitySites() const
{
    std::set<std::string> sites;
    for (const auto& [site, entry] : siteShields)
        if (entry.compatibility) sites.insert(site);
    return sites;
}

std::vector<std::pair<std::string, int32_t>> ShieldSitePolicies(const SiteShieldChoices& choices)
{
    const auto& shields = choices.shields;
    const bool down = shields.off || shields.compatibility;
    const int32_t level = down || choices.blockerOff ? 0 : shields.blocking == "standard" ? 1
        : shields.blocking == "aggressive" ? 2 : -1;
    return {{"content-blocker", level}, {"cross-site-cookies", down || choices.crossSiteCookies ? 1 : -1},
        {"fingerprinting", down || choices.fingerprintingOff ? 0 : -1},
        {"cookie-notices", down || shields.cookieNoticesShown ? 0 : -1}, {"annoyances", down ? 0 : -1},
        {"javascript", shields.scriptsOff ? 0 : -1}, {"https-only", shields.httpsOnly ? 1 : shields.httpsOnlyOff ? 0 : -1},
        {"hardened", shields.hardened ? 1 : shields.hardenedOff ? 0 : -1},
        {"extensions", shields.compatibility ? 0 : -1}};
}

namespace {
// The sites fingerprinting protection is off for are kept by #322's
// Profile::fingerprintingOff. Read and written through these, the shield
// choices work with a profile that has it and one that does not yet.
template<typename P> bool FingerprintingOff(const P& profile, const std::string& site)
{
    if constexpr (requires { profile.fingerprintingOff.count(site); }) return profile.fingerprintingOff.count(site) > 0;
    else return false;
}
template<typename P> bool SetFingerprintingOff(P& profile, const std::string& site, bool off)
{
    if constexpr (requires { profile.fingerprintingOff.insert(site); })
        return off ? profile.fingerprintingOff.insert(site).second : profile.fingerprintingOff.erase(site) > 0;
    else return false;
}
template<typename P> void AddFingerprintingSites(const P& profile, std::set<std::string>& sites)
{
    if constexpr (requires { profile.fingerprintingOff.begin(); })
        sites.insert(profile.fingerprintingOff.begin(), profile.fingerprintingOff.end());
}
template<typename P> constexpr bool HasFingerprintingSites()
{
    return requires(const P& profile) { profile.fingerprintingOff.begin(); };
}
}

bool SiteFingerprintingChoices()
{
    return HasFingerprintingSites<Profile>();
}

SiteShieldChoices Profile::ShieldChoices(const std::string& site) const
{
    SiteShieldChoices choices;
    if (auto found = siteShields.find(site); found != siteShields.end()) choices.shields = found->second;
    choices.blockerOff = contentBlockingOff.count(site) > 0;
    choices.crossSiteCookies = crossSiteCookieSites.count(site) > 0;
    choices.fingerprintingOff = FingerprintingOff(*this, site);
    return choices;
}

bool Profile::SetShieldChoices(const std::string& input, const SiteShieldChoices& choices)
{
    const std::string site = CrossSiteCookieSite(input);
    if (site.empty()) return false;
    bool changed = false;
    auto keep = [&](std::set<std::string>& sites, bool listed) {
        changed |= listed ? sites.insert(site).second : sites.erase(site) > 0;
    };
    keep(contentBlockingOff, choices.blockerOff);
    keep(crossSiteCookieSites, choices.crossSiteCookies);
    changed |= SetFingerprintingOff(*this, site, choices.fingerprintingOff);
    if (choices.shields.empty()) changed |= siteShields.erase(site) > 0;
    else if (auto& entry = siteShields[site]; !(entry == choices.shields)) {
        entry = choices.shields;
        changed = true;
    }
    return changed;
}

std::set<std::string> Profile::BlockerSitesOff() const
{
    std::set<std::string> sites(contentBlockingOff.begin(), contentBlockingOff.end());
    for (const auto& [site, entry] : siteShields)
        if (entry.off || entry.compatibility) sites.insert(site);
    return sites;
}

std::set<std::string> Profile::ShieldSites() const
{
    std::set<std::string> sites(contentBlockingOff.begin(), contentBlockingOff.end());
    sites.insert(crossSiteCookieSites.begin(), crossSiteCookieSites.end());
    for (const auto& [site, entry] : siteShields)
        if (!entry.empty()) sites.insert(site);
    AddFingerprintingSites(*this, sites);
    return sites;
}

bool Profile::SetSitePermission(const std::string& permission, const std::string& origin, std::optional<bool> allowed, int64_t until)
{
    const auto& names = SitePermissionNames();
    if (std::find(names.begin(), names.end(), permission) == names.end()) return false;
    // Only web origins: scheme://host[:port], nothing after; storage access
    // is answered for a pair of sites.
    const bool web = origin.rfind("https://", 0) == 0 || origin.rfind("http://", 0) == 0;
    const size_t host = origin.find("://") + 3;
    if (permission == "storage-access" ? !StorageAccessPair(origin)
        : !web || origin.size() <= host || origin.size() > 300 || origin.find_first_of(std::string_view("/?#\\ \0", 6), host) != std::string::npos)
        return false;
    auto& origins = sitePermissions[permission];
    auto& untils = sitePermissionUntil[permission];
    const int64_t before = SitePermissionUntil(permission, origin);
    if (!allowed || until <= 0) untils.erase(origin);
    else untils[origin] = until;
    if (untils.empty()) sitePermissionUntil.erase(permission);
    if (!allowed) {
        const bool erased = origins.erase(origin) > 0;
        if (origins.empty()) sitePermissions.erase(permission);
        return erased;
    }
    auto [entry, inserted] = origins.try_emplace(origin, *allowed);
    if (!inserted && entry->second == *allowed && before == std::max<int64_t>(until, 0)) return false;
    entry->second = *allowed;
    return true;
}

int64_t Profile::SitePermissionUntil(const std::string& permission, const std::string& origin) const
{
    // Only for an answer that is saved: ForgetSite() and others remove
    // answers from sitePermissions alone.
    const auto origins = sitePermissions.find(permission);
    if (origins == sitePermissions.end() || !origins->second.count(origin)) return 0;
    const auto untils = sitePermissionUntil.find(permission);
    if (untils == sitePermissionUntil.end()) return 0;
    const auto found = untils->second.find(origin);
    return found == untils->second.end() ? 0 : found->second;
}

std::vector<std::tuple<std::string, std::string, bool>> Profile::DropExpiredSitePermissions(int64_t now)
{
    std::vector<std::tuple<std::string, std::string, bool>> dropped;
    for (auto& [permission, untils] : sitePermissionUntil)
        for (const auto& [origin, until] : untils) {
            if (until > now) continue;
            auto origins = sitePermissions.find(permission);
            if (origins == sitePermissions.end()) continue;
            if (auto entry = origins->second.find(origin); entry != origins->second.end()) {
                dropped.emplace_back(permission, origin, entry->second);
                origins->second.erase(entry);
            }
        }
    for (const auto& [permission, origin, allowed] : dropped) {
        sitePermissionUntil[permission].erase(origin);
        if (sitePermissions[permission].empty()) sitePermissions.erase(permission);
    }
    std::erase_if(sitePermissionUntil, [&](auto& entry) {
        std::erase_if(entry.second, [&](const auto& item) { return item.second <= now; });
        return entry.second.empty();
    });
    return dropped;
}

bool Profile::SetProtocolHandler(const std::string& scheme, const ProtocolHandler& handler)
{
    if (!ValidProtocolHandler(scheme, handler) || (protocolHandlers.find(scheme) == protocolHandlers.end() && protocolHandlers.size() >= 1000)) return false;
    if (auto found = protocolHandlers.find(scheme); found != protocolHandlers.end() && found->second == handler) return false;
    protocolHandlers[scheme] = handler;
    return true;
}
bool Profile::RemoveProtocolHandler(const std::string& scheme)
{
    bool removed = protocolHandlers.erase(scheme) != 0;
    removed |= externalApplications.erase(scheme) != 0;
    return declinedProtocolHandlers.erase(scheme) != 0 || removed;
}
bool Profile::AllowExternalApplication(const std::string& scheme, const std::string& origin, bool allowed)
{
    if (!allowed) {
        auto found = externalApplications.find(scheme);
        if (found == externalApplications.end() || !found->second.erase(origin)) return false;
        if (found->second.empty()) externalApplications.erase(found);
        return true;
    }
    if (!IsExternalScheme(scheme) || ProtocolOrigin(origin) != origin || origin.size() > 300) return false;
    if (!externalApplications.count(scheme) && externalApplications.size() >= 1000) return false;
    auto& origins = externalApplications[scheme];
    return origins.size() < 1000 && origins.insert(origin).second;
}
bool Profile::ExternalApplicationAllowed(const std::string& scheme, const std::string& origin) const
{
    const auto found = externalApplications.find(scheme);
    return !origin.empty() && found != externalApplications.end() && found->second.count(origin);
}

std::vector<std::string> Profile::AcceptedCertificates(const std::string& host, int64_t now) const
{
    std::vector<std::string> accepted;
    for (const auto& certificate : trustedCertificates)
        if (!host.empty() && certificate.host == host && !TrustedCertificateExpired(certificate, now)) accepted.push_back(certificate.sha256);
    return accepted;
}

bool Profile::TrustCertificate(const TrustedCertificate& certificate)
{
    auto lower = [](std::string text) {
        for (auto& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        return text;
    };
    TrustedCertificate stored = certificate;
    stored.host = lower(stored.host);
    stored.sha256 = lower(stored.sha256);
    // Accepted again: the week starts again.
    for (auto& existing : trustedCertificates)
        if (existing.host == stored.host && existing.sha256 == stored.sha256) {
            if (existing.added >= stored.added) return false;
            existing.added = stored.added;
            return true;
        }
    trustedCertificates.push_back(std::move(stored));
    return true;
}
// Local date (and time) for backup names: 2026-10-20 (-131502).
static std::string Stamp(int64_t seconds, bool withTime)
{
    const std::time_t time = static_cast<std::time_t>(seconds);
    std::tm local { };
    char text[32] = "";
    if (localtime_r(&time, &local)) std::strftime(text, sizeof text, withTime ? "%Y-%m-%d-%H%M%S" : "%Y-%m-%d", &local);
    return text;
}
static std::filesystem::path PreviousCopy(std::filesystem::path path) { path += ".1"; return path; }
static std::filesystem::path DailyPrefix(const std::filesystem::path& path)
{
    auto prefix = path.stem();
    prefix += "-backup-";
    return prefix;
}

// ---------------------------------------------------------------- unfinished files (#849)

// The names of the files that this process writes now.
static std::mutex sWritingMutex;
static std::set<std::filesystem::path> sWriting;
struct Writing {
    std::filesystem::path file;
    ~Writing()
    {
        std::lock_guard lock(sWritingMutex);
        sWriting.erase(file.filename());
    }
};
// The name of the file that `name` was to replace, when it is one that
// WriteFileAtomically made: NAME.tmp-X, or NAME.XXXXXX of versions before
// December 2026. The latter must look random: profile.json.backup, .Broken and
// .251223 are somebody's own copies.
static std::optional<std::filesystem::path::string_type> UnfinishedOf(const std::filesystem::path::string_type& name, bool& old)
{
    const auto lower = [](auto c) { return c >= 'a' && c <= 'z'; };
    const auto upper = [](auto c) { return c >= 'A' && c <= 'Z'; };
    const auto digit = [](auto c) { return c >= '0' && c <= '9'; };
    const auto dot = name.rfind('.');
    if (dot == name.npos || !dot) return std::nullopt;
    auto end = name.substr(dot + 1);
    const auto mark = std::filesystem::path("tmp-").native();
    old = !end.starts_with(mark);
    if (end.starts_with(mark) && end.size() > mark.size()) {
        for (auto c : end.substr(mark.size()))
            if (!lower(c) && !upper(c) && !digit(c) && c != '-') return std::nullopt;
        return name.substr(0, dot);
    }
    const auto lowers = std::count_if(end.begin(), end.end(), lower), uppers = std::count_if(end.begin(), end.end(), upper),
        digits = std::count_if(end.begin(), end.end(), digit);
    if (end.size() != 6 || lowers + uppers + digits != 6 || lowers == 6 || uppers == 6 || digits == 6 || (upper(end[0]) && lowers == 5))
        return std::nullopt;
    return name.substr(0, dot);
}
template<typename Wanted>
static void RemoveUnfinished(const std::filesystem::path& folder, int64_t olderThan, bool profile, const Wanted& wanted)
{
    std::lock_guard lock(sWritingMutex);
    std::vector<std::filesystem::path> found;
    std::error_code error;
    for (auto entry = std::filesystem::directory_iterator(folder.empty() ? std::filesystem::path(".") : folder, error);
        !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        bool old = false;
        const auto of = UnfinishedOf(entry->path().filename().native(), old);
        if (!of || !wanted(*of) || sWriting.contains(entry->path().filename())) continue;
#ifdef _WIN32
        std::error_code ignored;
        struct _stat64 status { };
        if (!std::filesystem::is_regular_file(entry->symlink_status(ignored)) || _wstat64(entry->path().c_str(), &status)) continue;
#else
        struct stat status { };
        if (lstat(entry->path().c_str(), &status) || !S_ISREG(status.st_mode) || status.st_uid != geteuid()) continue;
        // As mkstemp makes them.
        if (old && (status.st_mode & 07777) != 0600) continue;
#endif
        // An old name also needs the content: a profile, or nothing yet.
        if (old && profile) {
            std::ifstream file(entry->path(), std::ios::binary);
            if (const int first = file.get(); !file.is_open() || (first != std::ifstream::traits_type::eof() && first != '{')) continue;
        }
        if (olderThan && std::time(nullptr) - static_cast<int64_t>(status.st_mtime) < olderThan) continue;
        found.push_back(entry->path());
    }
    for (const auto& file : found) std::filesystem::remove(file, error);
}
void RemoveUnfinishedFiles(const std::filesystem::path& path, int64_t olderThan)
{
    RemoveUnfinished(path.parent_path(), olderThan, false, [name = path.filename().native()](const auto& of) { return of == name; });
}

// ---------------------------------------------------------------- a save cut short (#908)

// Which save a temporary file of the profile has, and what a whole one is:
// COUNT-LENGTH-CHECKSUM, in its name (profile.json.tmp-COUNT-LENGTH-CHECKSUM-X).
struct UnfinishedSave {
    uint64_t count = 0, length = 0, checksum = 0;
};
static uint64_t Checksum(std::string_view data)
{
    uint64_t hash = 0xcbf29ce484222325; // FNV-1a: against a cut or empty file, not an attacker
    for (const unsigned char c : data) hash = (hash ^ c) * 0x100000001b3;
    return hash;
}
static std::string NameOf(const UnfinishedSave& save)
{
    char text[64];
    std::snprintf(text, sizeof text, "%llu-%llu-%016llx-", static_cast<unsigned long long>(save.count),
        static_cast<unsigned long long>(save.length), static_cast<unsigned long long>(save.checksum));
    return text;
}
static std::optional<UnfinishedSave> UnfinishedSaveOf(const std::filesystem::path& file, const std::filesystem::path& path)
{
    const auto start = (path.filename() += ".tmp-").native(), native = file.filename().native();
    if (!native.starts_with(start)) return std::nullopt;
    std::string name;
    for (const auto c : native.substr(start.size())) {
        if (c < '-' || c > 'z') return std::nullopt;
        name += static_cast<char>(c);
    }
    UnfinishedSave save;
    const char *c = name.data(), *end = c + name.size();
    for (auto [value, base] : { std::pair { &save.count, 10 }, std::pair { &save.length, 10 }, std::pair { &save.checksum, 16 } }) {
        const auto [stop, error] = std::from_chars(c, end, *value, base);
        if (error != std::errc() || stop == end || *stop != '-') return std::nullopt;
        c = stop + 1;
    }
    return c != end && save.count && name.starts_with(NameOf(save)) ? std::optional(save) : std::nullopt;
}
// Held while the profile is saved, and while a start looks for a save cut
// short: such a file is then nobody's work. It is tried for `wait` at most, and
// what cannot be locked (a read-only folder) is saved and read without.
struct SavingLock {
    SavingLock(std::filesystem::path path, std::chrono::milliseconds wait)
        : descriptor(file::Open(path += ".lock"))
        , held(descriptor >= 0 && Lock(descriptor, std::chrono::steady_clock::now() + wait))
    {
    }
    static bool Lock(int descriptor, std::chrono::steady_clock::time_point end)
    {
        for (;;) {
            const int failure = file::Lock(descriptor, false);
            if (failure != EWOULDBLOCK || std::chrono::steady_clock::now() >= end) return !failure;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    ~SavingLock()
    {
        if (descriptor >= 0) file::Close(descriptor);
    }
    SavingLock(const SavingLock&) = delete;
    SavingLock& operator=(const SavingLock&) = delete;
    const int descriptor;
    const bool held;
};
// Every save has a higher count than the ones before it, also of a profile
// that was put together anew.
static uint64_t SaveCount(const std::filesystem::path& path, uint64_t known, bool next)
{
    static std::mutex mutex;
    static std::map<std::filesystem::path, uint64_t> counts;
    std::lock_guard lock(mutex);
    auto& count = counts[path];
    count = std::max(count, known);
    return next ? ++count : count;
}

void (*gWriteStepForTests)() = nullptr;
#ifndef _WIN32
static void WriteStep()
{
    if (gWriteStepForTests) gWriteStepForTests();
}
// The renames in it are on the disk too, or a power cut may undo them. Nothing
// depends on it: not every file system can.
static void FlushFolder(const std::filesystem::path& folder)
{
    const int descriptor = open(folder.empty() ? "." : folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (descriptor < 0) return;
    (void)!fsync(descriptor);
    close(descriptor);
}
#endif
// Writes data to a new file beside path, on the disk before it returns, and
// renames it to path.
static void WriteFileAtomically(const std::filesystem::path& path, const std::string& data,
    bool keepPrevious = false, uint64_t count = 0)
{
    const std::string save = count ? NameOf({ count, data.size(), Checksum(data) }) : std::string();
    Writing writing;
#ifdef _WIN32
    // Keep the full Unicode path. ReplaceFile rotates the backup and publishes
    // the flushed snapshot without a gap in which profile.json is missing.
    auto temporary = path;
    temporary += L".tmp-" + std::wstring(save.begin(), save.end()) + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    {
        std::lock_guard lock(sWritingMutex);
        sWriting.insert((writing.file = temporary).filename());
    }
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    const auto fail = [] { throw std::system_error(GetLastError(), std::system_category()); };
    if (file == INVALID_HANDLE_VALUE) fail();
    try {
        DWORD written = 0;
        if (!WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr)) fail();
        if (written != data.size()) throw std::runtime_error("Incomplete profile write");
        if (!FlushFileBuffers(file)) fail();
        CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
        // Another program may hold the file for a moment, as at the start.
        for (int tries = 0;; ++tries) {
            if (keepPrevious && std::filesystem::exists(path)
                    ? ReplaceFileW(path.c_str(), temporary.c_str(), PreviousCopy(path).c_str(), 0, nullptr, nullptr)
                    : MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) break;
            const auto error = GetLastError();
            if (tries == 20 || (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_UNABLE_TO_REMOVE_REPLACED)) {
                SetLastError(error);
                fail();
            }
            Sleep(50);
        }
    } catch (...) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        DeleteFileW(temporary.c_str());
        throw;
    }
#else
    std::string temporary = path.string() + ".tmp-" + save + "XXXXXX";
    int fd = -1;
    {
        // Known as being written before anybody can take it for a leftover.
        std::lock_guard lock(sWritingMutex);
        fd = mkstemp(temporary.data());
        if (fd >= 0) sWriting.insert((writing.file = temporary).filename());
    }
    if (fd < 0) throw std::runtime_error(std::strerror(errno));
    WriteStep();
    try {
        size_t written = 0;
        while (written < data.size()) {
            ssize_t count = write(fd, data.data() + written, data.size() - written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw std::runtime_error(std::strerror(errno));
            written += count;
        }
        WriteStep();
        if (fsync(fd) != 0) throw std::runtime_error(std::strerror(errno));
        WriteStep();
        const int closed = close(fd);
        fd = -1;
        if (closed != 0) throw std::runtime_error(std::strerror(errno));
        if (keepPrevious) rename(path.c_str(), PreviousCopy(path).c_str());
        WriteStep();
        if (rename(temporary.c_str(), path.c_str()) != 0) throw std::runtime_error(std::strerror(errno));
    } catch (...) {
        if (fd >= 0) close(fd);
        unlink(temporary.c_str());
        throw;
    }
    WriteStep();
    if (keepPrevious) FlushFolder(path.parent_path());
    WriteStep();
#endif
}

static std::optional<int64_t> ModificationTime(const std::filesystem::path& path)
{
#ifdef _WIN32
    struct _stat64 status { };
    if (_wstat64(path.c_str(), &status)) return std::nullopt;
#else
    struct stat status { };
    if (stat(path.c_str(), &status)) return std::nullopt;
#endif
    return status.st_mtime;
}

void WriteProfileFile(const std::filesystem::path& path, const std::string& bytes)
{
    WriteFileAtomically(path, bytes);
    // Once in each run: what an earlier one left when it was killed.
    static std::mutex mutex;
    static std::set<std::filesystem::path> looked;
    {
        std::lock_guard lock(mutex);
        if (!looked.insert(path).second) return;
    }
    RemoveUnfinishedFiles(path, kUnfinishedSeconds);
}

// Those of the profile and of the copies that Backups() lists.
static void RemoveUnfinishedProfiles(const std::filesystem::path& path, int64_t olderThan)
{
    const auto name = path.filename().native(), previous = PreviousCopy(path).filename().native(),
        prefix = DailyPrefix(path).native(), extension = path.extension().native();
    RemoveUnfinished(path.parent_path(), olderThan, true, [&](const auto& of) {
        return of == name || of == previous || (of.starts_with(prefix) && of.ends_with(extension));
    });
}

std::vector<std::filesystem::path> Profile::Backups(const std::filesystem::path& path)
{
    std::vector<std::filesystem::path> result;
    std::error_code error;
    if (std::filesystem::is_regular_file(PreviousCopy(path), error)) result.push_back(PreviousCopy(path));
    const auto prefix = DailyPrefix(path).native(), extension = path.extension().native();
    std::vector<std::filesystem::path> daily;
    for (auto entry = std::filesystem::directory_iterator(path.parent_path(), error);
        !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        const auto name = entry->path().filename().native();
        if (name.size() > prefix.size() + extension.size() && name.compare(0, prefix.size(), prefix) == 0
            && name.compare(name.size() - extension.size(), extension.size(), extension) == 0)
            daily.push_back(name);
    }
    // The dates sort as text.
    std::sort(daily.rbegin(), daily.rend());
    for (const auto& name : daily) result.push_back(path.parent_path() / name);
    return result;
}
std::vector<std::filesystem::path> Profile::DamagedCopies(const std::filesystem::path& path)
{
    std::vector<std::filesystem::path> result;
    std::error_code error;
    const auto prefix = (path.stem() += ".damaged-").native(), extension = path.extension().native();
    for (auto entry = std::filesystem::directory_iterator(path.parent_path(), error);
        !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        const auto name = entry->path().filename().native();
        if (name.size() > prefix.size() + extension.size() && name.starts_with(prefix) && name.ends_with(extension))
            result.push_back(entry->path());
    }
    return result;
}
void Profile::ReplaceTabsUsedSince(int64_t since, const std::vector<WindowSession>& open)
{
    const bool used = since <= 0 || std::any_of(windows.begin(), windows.end(), [&](const auto& window) {
        for (size_t i = 0; i < window.tabs.size(); ++i)
            if (const auto time = i < window.lastUsed.size() ? window.lastUsed[i] : 0; !time || time >= since) return true;
        return false;
    });
    if (used) windows = open;
}
bool Profile::SaveRemoval(const std::filesystem::path& path, std::string& error, int64_t now) const
{
    if (!Save(path, error, now)) return false;
    std::string failed;
    std::error_code ignored;
    if (!Save(PreviousCopy(path), failed, 0, false)) std::filesystem::remove(PreviousCopy(path), ignored);
    return true;
}
void Profile::ScrubBackups(const std::filesystem::path& path, const std::function<void(Profile&)>& removal)
{
    std::error_code ignored;
    for (const auto& copy : Backups(path)) {
        std::string error;
        Profile profile = Load(copy, error);
        if (error.empty()) {
            removal(profile);
            if (profile.Save(copy, error, 0, false)) continue;
        }
        std::filesystem::remove(copy, ignored);
    }
    for (const auto& damaged : DamagedCopies(path)) std::filesystem::remove(damaged, ignored);
    // Whoever clears the profile holds its lock: nobody else writes it.
    RemoveUnfinishedProfiles(path, 0);
}
static std::filesystem::path DamagedName(const std::filesystem::path& path, int64_t now)
{
    auto damaged = path.parent_path() / path.stem();
    damaged += ".damaged-" + Stamp(now, true);
    damaged += path.extension();
    return damaged;
}
// Something in the file was left out, and the next save goes over it (#896):
// a copy for a week, as of a damaged file; one, however often it is read.
static void KeepAsItIs(const std::filesystem::path& path, int64_t now)
{
    std::error_code ignored;
    for (const auto& copy : Profile::DamagedCopies(path))
        if (ReadProfileFile(copy, kMaxProfileFile) == ReadProfileFile(path, kMaxProfileFile))
            return;
    try {
        if (const auto data = ReadProfileFile(path, kMaxProfileFile)) WriteFileAtomically(DamagedName(path, now), *data);
    } catch (const std::exception&) { }
}
// Summit was ended while it waited for the disk to have its last save, for
// example by the desktop at the end of a logout: the whole file is there under
// its temporary name (#908). It is used in place of the older profile or copy
// that was read, when it certainly is the later one: by the count in both, not
// by the files' times.
static void UseUnfinishedSave(const std::filesystem::path& path, int64_t now, ProfileLoad& result)
{
    // Without a count an older Summit wrote it, perhaps later than the file.
    if (!result.writable || !result.profile.saves) return;
    std::map<uint64_t, std::filesystem::path, std::greater<>> found;
    std::error_code error, ignored;
    for (auto entry = std::filesystem::directory_iterator(path.parent_path(), error);
        !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        const auto save = UnfinishedSaveOf(entry->path(), path);
        if (!save || save->count <= result.profile.saves || save->length > kMaxProfileFile) continue;
#ifdef _WIN32
        if (!std::filesystem::is_regular_file(entry->symlink_status(ignored))) continue;
#else
        struct stat status { };
        if (lstat(entry->path().c_str(), &status) || !S_ISREG(status.st_mode) || status.st_uid != geteuid()) continue;
#endif
        found.emplace(save->count, entry->path());
    }
    if (found.empty()) return;
    const SavingLock lock(path, std::chrono::milliseconds(500));
    if (!lock.held) return; // another Summit saves it now
    if (result.error.empty()) {
        // Another one may have saved it since it was read.
        std::string failure;
        if (Profile::Load(path, failure).saves != result.profile.saves || !failure.empty()) return;
    }
    for (const auto& [count, file] : found) {
        const auto save = UnfinishedSaveOf(file, path);
        const auto data = ReadProfileFile(file, kMaxProfileFile);
        if (!data || data->size() != save->length || Checksum(*data) != save->checksum) continue;
        std::string failure;
        Profile profile;
        try {
            profile = Profile::FromJSON(json::parse(*data), failure);
        } catch (const std::exception&) { continue; }
        if (!failure.empty() || profile.saves != count) continue;
        // On the disk first, as in a save; if not, the next save writes it.
        if (const int descriptor = file::Open(file); descriptor >= 0) {
            const bool flushed = file::Flush(descriptor);
            file::Close(descriptor);
            if (flushed) {
                if (result.error.empty()) std::filesystem::rename(path, PreviousCopy(path), ignored);
                std::filesystem::rename(file, path, ignored);
#ifndef _WIN32
                FlushFolder(path.parent_path());
#endif
            }
        }
        std::fprintf(stderr, "Summit: the profile is from a save that was cut short\n");
        result.profile = std::move(profile);
        // Nothing was lost.
        result.error.clear();
        result.restoredFrom.clear();
        result.restoredTime = 0;
        if (result.profile.leftOut) {
            KeepAsItIs(path, now);
            result.profile.syncReceipt.clear(); // as in LoadFinished()
        }
        return;
    }
}
// The profile, or the newest copy that can be read.
static ProfileLoad LoadFinished(const std::filesystem::path& path, int64_t now, std::chrono::milliseconds wait)
{
    ProfileLoad result;
    std::error_code ignored;
    // Damaged copies older than a week are of no more use (#425).
    for (const auto& damaged : Profile::DamagedCopies(path)) {
        if (auto time = ModificationTime(damaged); time && now - *time > Profile::kDamagedCopySeconds)
            std::filesystem::remove(damaged, ignored);
    }
    bool present = Present(path);
    result.profile = Profile::Load(path, result.error);
    // A virus scanner or a backup holds the file for a moment.
    for (const auto end = std::chrono::steady_clock::now() + wait; result.error == kUnreadable && std::chrono::steady_clock::now() < end;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        present = Present(path);
        result.profile = Profile::Load(path, result.error);
    }
    const bool unreadable = result.error == kUnreadable;
    if (present && result.error.empty()) {
        if (result.profile.leftOut) {
            KeepAsItIs(path, now);
            result.profile.syncReceipt.clear();
        }
        return result;
    }
    if (result.error == kUnknownVersion) {
        result.writable = false;
        return result;
    }
    const auto backups = Profile::Backups(path);
    // A first start.
    if (!present && backups.empty()) return result;
    // Gone, with copies left: a save cut short between its two renames.
    if (!present) result.error = "The profile file is missing";
    for (const auto& backup : backups) {
        std::string failure;
        auto restored = Profile::Load(backup, failure);
        if (!failure.empty()) continue;
        result.profile = std::move(restored);
        result.profile.syncReceipt.clear();
        result.restoredFrom = backup;
        if (auto time = ModificationTime(backup)) result.restoredTime = *time;
        break;
    }
    if (unreadable) {
        // It may be all right. A copy to look at, and nothing is saved over it.
        result.writable = false;
        result.unreadable = true;
        result.error += result.restoredFrom.empty() ? " Nothing is saved until Summit starts again and can read it."
                                                    : " Summit shows a copy of it, and nothing is saved until Summit starts again and can read it.";
    } else if (present) {
        // Kept for whoever wants to look, out of the way of the next save.
        const auto damaged = DamagedName(path, now);
        std::filesystem::rename(path, damaged, ignored);
        if (!ignored) result.damagedCopy = damaged;
        else result.writable = false;
    }
    return result;
}
ProfileLoad Profile::LoadOrRestore(const std::filesystem::path& path, int64_t now, std::chrono::milliseconds wait)
{
    auto result = LoadFinished(path, now, wait);
    UseUnfinishedSave(path, now, result);
    SaveCount(path, result.profile.saves, false);
    // Another Summit may be writing one now (only later is it known whether
    // this one gets the profile's lock).
    RemoveUnfinishedProfiles(path, kUnfinishedSeconds);
    return result;
}
// What Serialize() adds after the rest, or only at times, and what only older
// versions wrote and FromJSON() still reads.
static bool WrittenApart(std::string_view name)
{
    static constexpr std::string_view kNames[] = { "history", "saves", "syncReceipt", "pins", "pinsJoined", "spaceThemesLost", "lostSettings", "pinsWithoutContainer", "earlierContainerNames" };
    return std::find(std::begin(kNames), std::end(kNames), name) != std::end(kNames);
}
static std::string NewerSettings(const json& document)
{
    // The names this version writes: those of an empty profile.
    static const std::set<std::string> known = [] {
        std::set<std::string> names;
        const auto written = json::parse(Profile().Serialize());
        for (const auto& [name, value] : written.items()) names.insert(name);
        return names;
    }();
    json newer = json::object();
    for (const auto& [name, value] : document.items())
        if (!known.contains(name) && !WrittenApart(name)) newer[name] = value;
    if (newer.empty()) return {};
    auto text = newer.dump(-1, ' ', false, json::error_handler_t::replace);
    return text.size() <= Profile::kMaxNewerSettings ? text : std::string();
}

// The vendored json::dump creates a new string for every value. Use its
// serializer with our own storage so we can reserve or reuse the buffer.
static auto ProfileSerializer(std::string& output)
{
    return nlohmann::detail::serializer<json>(nlohmann::detail::output_adapter<char>(output), ' ', json::error_handler_t::replace);
}

std::string Profile::Serialize(uint64_t count) const
{
    if (!count) count = saves;
    std::string data;
    {
        // Open windows' tabs first, then closed tabs and windows, newest first.
        size_t stateBudget = kMaxSessionStateTotal;
        json sessions = json::array();
        for (const auto& window : windows) {
            json item = {{"tabs", EncodeTabs(window.tabs, stateBudget)}, {"selected", window.selected}};
            for (size_t i = 0; i < window.tabs.size(); ++i)
                if (window.tabs[i].byForgetting) item["tabs"][i]["byForgetting"] = true;
            if (window.pinned) item["pinned"] = window.pinned;
            for (size_t i = 0; i < std::min(window.pinned, window.pinTargets.size()); ++i)
                item["pinTargets"].push_back(SyncAuthorizationURL(window.pinTargets[i]) ? "" : WebActionURL(window.pinTargets[i]));
            if (std::any_of(window.pinIDs.begin(), window.pinIDs.end(), [](const std::string& id) { return !id.empty(); }))
                for (size_t i = 0; i < std::min(window.pinned, window.pinIDs.size()); ++i) item["pinIDs"].push_back(window.pinIDs[i]);
            if (std::any_of(window.pinTitles.begin(), window.pinTitles.end(), [](const std::string& title) { return !title.empty(); }))
                for (size_t i = 0; i < std::min(window.pinned, window.pinTitles.size()); ++i) item["pinTitles"].push_back(window.pinTitles[i]);
            if (!window.lastUsed.empty())
                item["lastUsed"] = window.lastUsed;
            if (std::any_of(window.containers.begin(), window.containers.end(), [](uint32_t container) { return container != 0; }))
                item["containers"] = window.containers;
            if (!window.groups.empty()) {
                json groups = json::array();
                for (const auto& group : window.groups) {
                    groups.push_back({{"title", group.title}, {"color", group.color}, {"collapsed", group.collapsed}});
                    if (group.parent) groups.back()["parent"] = group.parent;
                }
                item["groups"] = std::move(groups);
                item["tabGroups"] = window.tabGroups;
            }
            if (!window.pinFolders.empty()) {
                for (const auto& folder : window.pinFolders)
                    item["pinFolders"].push_back({{"title", folder.title}, {"icon", folder.icon}, {"color", folder.color}});
                item["pinFolderOf"] = window.pinFolderOf;
            }
            if (!window.sidebar.empty()) item["sidebar"] = window.sidebar;
            if (std::any_of(window.tabSpaces.begin(), window.tabSpaces.end(), [](const std::string& space) { return !space.empty(); }))
                item["tabSpaces"] = window.tabSpaces;
            if (!window.space.empty()) item["space"] = window.space;
            if (window.compact) item["compact"] = true;
            if (!window.closedPins.empty()) item["closedPins"] = window.closedPins;
            if (window.onlyPins) item["onlyPins"] = true;
            if (window.focus) item["focus"] = true;
            if (!window.tilings.empty()) {
                json tilings = json::array();
                for (const auto& tiling : window.tilings) {
                    json entry = {{"lines", tiling.lines}, {"columns", tiling.columns}, {"arrangement", tiling.arrangement},
                        {"lineShares", tiling.lineShares}, {"tileShares", tiling.tileShares}};
                    if (tiling.leader >= 0 && tiling.follower >= 0) { entry["leader"] = tiling.leader; entry["follower"] = tiling.follower; }
                    tilings.push_back(std::move(entry));
                }
                item["tilings"] = std::move(tilings);
            }
            if (!window.hiddenTabs.empty()) item["hiddenTabs"] = window.hiddenTabs;
            if (std::any_of(window.tabValues.begin(), window.tabValues.end(), [](const std::string& value) { return !value.empty(); }))
                item["tabValues"] = window.tabValues;
            if (!window.windowValues.empty()) item["windowValues"] = window.windowValues;
            if (window.HasFrame()) item["frame"] = {window.frame[0], window.frame[1], window.frame[2], window.frame[3]};
            if (window.maximized) item["maximized"] = true;
            sessions.push_back(std::move(item));
        }
        json closed = json::array();
        std::vector<json> closedTabs(closedSessions.size());
        for (size_t i = closedSessions.size(); i-- > 0;) closedTabs[i] = EncodeTabs(closedSessions[i].tabs, stateBudget);
        for (size_t c = 0; c < closedSessions.size(); ++c) {
            const auto& session = closedSessions[c];
            auto tabs = std::move(closedTabs[c]);
            size_t end = c + 1;
            while (session.batch && end < closedSessions.size() && closedSessions[end].batch == session.batch) ++end;
            if (end - c > 1) {
                // One item, which older versions read as a closed window.
                json indexes = json::array();
                tabs[0]["closedWindowTabID"] = session.id;
                indexes.push_back(session.index);
                for (size_t i = c + 1; i < end; ++i) {
                    closedTabs[i][0]["closedWindowTabID"] = closedSessions[i].id;
                    tabs.push_back(std::move(closedTabs[i][0]));
                    indexes.push_back(closedSessions[i].index);
                }
                closed.push_back({{"id", session.batch}, {"time", closedSessions[end - 1].time}, {"tabs", std::move(tabs)},
                    {"index", 0}, {"window", true}, {"indexes", std::move(indexes)}});
                c = end - 1;
                continue;
            }
            if (session.window) {
                for (size_t i = 0; i < session.tabs.size(); ++i)
                    if (auto id = session.tabs[i].closedWindowTabID) tabs[i]["closedWindowTabID"] = id;
            }
            closed.push_back({{"id", session.id}, {"time", session.time}, {"tabs", std::move(tabs)},
                {"index", session.index}, {"window", session.window}});
        }
        json trusted = json::array();
        for (const auto& certificate : trustedCertificates)
            trusted.push_back({{"host", certificate.host}, {"sha256", certificate.sha256},
                {"subject", certificate.subject}, {"added", certificate.added}});
        json handlers = json::object();
        for (const auto& [scheme, handler] : protocolHandlers)
            handlers[scheme] = {{"kind", handler.kind}, {"target", handler.target}, {"origin", handler.origin}};
        // The legacy fields need no copy of the window's back/forward lists.
        const WindowSession empty;
        const auto& first = windows.empty() ? empty : windows.front();
        json saved{{"version", 1}, {"tabs", Encode(first.tabs, EncodeTab)}, {"selected", first.selected},
            {"windows", std::move(sessions)}, {"closedSessions", std::move(closed)}, {"lastClosedSessionID", lastClosedSessionID},
            {"bookmarks", Encode(bookmarks.Pages())},
            {"bookmarkTree", {{"bar", EncodeBookmarks(bookmarks.Bar().children)}, {"other", EncodeBookmarks(bookmarks.Other().children)},
                {"barModified", bookmarks.Bar().modified}, {"otherModified", bookmarks.Other().modified},
                {"nextId", bookmarks.NextID()}}},
            {"readingList", [&] {
                json list = json::array();
                for (const auto& item : readingList)
                    list.push_back({{"id", item.id}, {"url", item.url}, {"title", item.title}, {"added", item.added},
                        {"read", item.read}, {"archived", item.archived}});
                return list;
            }()},
            {"homeURL", homeURL}, {"showBookmarksBar", showBookmarksBar}, {"verticalTabs", verticalTabs},
            {"verticalTabsCollapsed", verticalTabsCollapsed}, {"verticalTabsWidth", verticalTabsWidth}, {"extensionSidebarWidth", extensionSidebarWidth}, {"sidebarSide", sidebarSide}, {"addressInSidebar", addressInSidebar}, {"showVpnButton", showVpnButton},
            {"spaces", [&] {
                json list = json::object();
                for (const auto& [id, space] : spaces)
                    list[id] = {{"name", space.name}, {"icon", space.icon}, {"color", space.color}, {"order", space.order}};
                return list;
            }()},
            {"spaceThemes", [&] {
                json list = json::object();
                for (const auto& [id, space] : spaces) if (space.theme) list[id] = ThemeToJSON(*space.theme);
                return list;
            }()},
            {"spaceHours", [&] {
                json list = json::object();
                for (const auto& [id, space] : spaces) if (space.hours >= 0) list[id] = space.hours;
                return list;
            }()},
            {"spaceContainers", [&] {
                json list = json::object();
                for (const auto& [id, container] : spaceContainers) if (container && spaces.contains(id)) list[id] = container;
                return list;
            }()},
            {"spaceLocks", {{"spaces", spaceLocks.spaces}, {"minutes", spaceLocks.minutes}, {"withScreen", spaceLocks.withScreen}}},
            {"compactMode", compactMode},
            {"energySaver", {{"mode", energySaver}, {"unloadAfterMinutes", unloadUnusedMinutes}, {"keepAwake", keepAwakeSites}, {"busyTabWarnings", busyTabWarnings}}},
            {"translation", TranslationToJSON(translation)}, {"sinceLastVisit", SinceLastVisitToJSON(sinceLastVisit)}, {"zoomTextOnly", zoomTextOnly},
            {"caretBrowsing", caretBrowsing}, {"reduceMotion", reduceMotion}, {"increaseContrast", increaseContrast},
            {"minimumFontSize", minimumFontSize}, {"unloadWhenMemoryIsLow", unloadWhenMemoryIsLow}, {"freezeHiddenTabs", freezeHiddenTabs}, {"recordDownloadOrigin", recordDownloadOrigin}, {"shiftContextMenu", shiftContextMenu}, {"overrideColors", overrideColors},
            {"useWebsiteColors", useWebsiteColors}, {"pageTweaks", [&] {
                json hosts = json::object();
                for (const auto& [host, tweak] : pageTweaks) if (!tweak.OldEmpty()) hosts[host] = PageTweakJson(tweak);
                return hosts;
            }()}, {"pageTweakLooks", [&] {
                json hosts = json::object();
                for (const auto& [host, tweak] : pageTweaks)
                    if (auto look = PageTweakLookJson(tweak); look.is_object() && !tweak.Empty()) hosts[host] = std::move(look);
                return hosts;
            }()}, {"readerLook", ReaderLookJson(readerLook)}, {"localPageScripts", [&] {
                json grants = json::object();
                for (const auto& [host, tweak] : pageTweaks)
                    if (tweak.runScript && !tweak.script.empty()) grants[host] = tweak.runInPrivate;
                return grants;
            }()}, {"spellingLanguage", spellingLanguage}, {"restoreSession", restoreSession},
            {"recentTabOrder", recentTabOrder},
            {"tabPreferences", {{"pinnedClose", tabPreferences.pinnedClose}, {"unreadBadges", tabPreferences.unreadBadges},
                {"unreadBadgesOff", tabPreferences.unreadBadgesOff}, {"closeUnusedHours", tabPreferences.closeUnusedHours},
                {"shareAcrossWindows", tabPreferences.shareAcrossWindows}, {"newTabsNextToCurrent", tabPreferences.newTabsNextToCurrent}, {"returnToOpener", tabPreferences.returnToOpener},
                {"linkPreviewClick", tabPreferences.linkPreviewClick}, {"switchToOpen", tabPreferences.switchToOpen},
                {"hoverCards", tabPreferences.hoverCards}, {"switcherCards", tabPreferences.switcherCards}}},
            {"selectionSearchButton", selectionSearchButton}, {"hideToolbarWhileScrolling", hideToolbarWhileScrolling},
            {"pageMinimap", pageMinimap}, {"pullToReload", pullToReload},
            {"popUps", popUps}, {"smallWindowsAbove", smallWindowsAbove}, {"smallWindowHours", smallWindowHours},
            // Not in tabPreferences, where an older version would drop them.
            {"newTabsFirst", tabPreferences.newTabsFirst}, {"newTabsInGroup", tabPreferences.newTabsInGroup},
            {"autoPictureInPicture", autopip::ToJson(autoPictureInPicture)},
            {"darkPages", darkpages::ToJson(darkPages)}, {"darkPageSites", darkPageSites.Json()},
            {"startUnloaded", startUnloaded}, {"startPages", startPages},
            {"closeWarnings", {{"window", closeWarnings.window}, {"group", closeWarnings.group}, {"downloads", closeWarnings.downloads}}},
            {"blockNotificationRequests", blockNotificationRequests}, {"mutedSites", mutedSites},
            {"linkRouting", routing::ToJson(linkRouting)}, {"liveFolders", live::ToJson(liveFolders)}, {"feedFolders", live::FeedFoldersJson(liveFolders)},
            {"liveFolderDrafts", live::HiddenDraftsJson(liveFolders)},
            {"sentTabs", {{"waiting", sentTabs}, {"done", doneSentTabs}}}, {"mouse", mouse::ToJson(mouse)}, {"memorySaver", memorySaver},
            {"recentlyCleaned", Encode({ recentlyCleaned.end() - std::min(recentlyCleaned.size(), kOlderCleaned), recentlyCleaned.end() }, EncodeTab)},
            {"archivedTabs", EncodeArchive(recentlyCleaned, history)},
            {"archivedContainers", EncodeArchiveContainers(recentlyCleaned)},
            {"neverSuggest", neverSuggest},
            {"backgroundNotifications", backgroundNotifications},
            {"savePasswords", savePasswords}, {"suggestPasswords", suggestPasswords}, {"passwordNever", passwordNever}, {"spellChecking", spellChecking},
            {"preventCrossSiteTracking", preventCrossSiteTracking}, {"crossSiteCookieSites", crossSiteCookieSites},
            {"httpsFirst", httpsFirst}, {"httpsOnly", httpsOnly}, {"hardenedEverywhere", hardenedEverywhere}, {"hardenUnfamiliar", hardenUnfamiliar}, {"preloadPages", preloadPages}, {"deviceAccess", deviceAccess}, {"webrtcIPPolicy", webrtcIPPolicy}, {"vpnNetworkLock", vpnNetworkLock}, {"trustLocalAuthorities", trustLocalAuthorities},
            {"contentBlocking", contentBlocking}, {"contentBlockingOff", contentBlockingOff},
            {"contentBlockingNoticeShown", contentBlockingNoticeShown},
            {"fingerprintingProtection", fingerprintingProtection}, {"fingerprintingBlendIn", fingerprintingBlendIn}, {"fingerprintingOff", fingerprintingOff},
            {"vpnTimeZoneLookup", vpnTimeZoneLookup},
            {"showPrivacyStats", showPrivacyStats},
            {"removeTrackingParameters", removeTrackingParameters}, {"skipTrackingRedirects", skipTrackingRedirects},
            {"skipAMP", skipAMP}, {"forgetBounceTrackers", forgetBounceTrackers}, {"forgetSitesOnClose", forgetSitesOnClose},
            {"lockPrivateWindows", lockPrivateWindowsMinutes},
            {"lockPrivateWindowsOnScreenSaver", lockPrivateWindowsOnScreenSaver},
            {"closePrivateWindows", closePrivateWindowsMinutes},
            {"clearOnQuit", clearOnQuit}, {"clearFormsOnQuit", clearFormsOnQuit}, {"network", network::ToJSON(network)},
            {"containerProxies", [&] {
                json proxies = json::object();
                for (const auto& [identifier, proxy] : containerProxies)
                    proxies[std::to_string(identifier)] = network::ToJSON(network::NetworkChoices { proxy, {}, true, true })["proxy"];
                return proxies;
            }()},
            {"privateProxy", network::ToJSON(network::NetworkChoices { privateProxy, {}, true, true })["proxy"]},
            {"containerRules", [&] {
                json rules = json::array();
                for (const auto& rule : containerRules) {
                    rules.push_back({{"host", rule.host}, {"container", rule.container}});
                    if (!rule.name.empty()) rules.back()["name"] = rule.name;
                }
                return rules;
            }()},
            {"spaceContainerSources", ValidSpaceContainerSources(spaces, spaceContainers, spaceContainerSources)},
            {"temporaryContainers", temporaryContainers}, {"newTabContainer", newTabContainer},
            // Only what a site has chosen: a site without choices is not listed.
            {"siteShields", [&] {
                json sites = json::object();
                for (const auto& [site, entry] : siteShields) {
                    if (entry.empty()) continue;
                    json item = json::object();
                    if (entry.off) item["off"] = true;
                    if (!entry.blocking.empty()) item["blocking"] = entry.blocking;
                    if (entry.scriptsOff) item["scriptsOff"] = true;
                    if (entry.httpsOnly) item["httpsOnly"] = true;
                    if (entry.cookieNoticesShown) item["cookieNoticesShown"] = true;
                    if (entry.linkTrackingKept) item["linkTrackingKept"] = true;
                    if (entry.forgetOnClose) item["forgetOnClose"] = true;
                    if (entry.keepSignedIn) item["keepSignedIn"] = true;
                    if (entry.hardened) item["hardened"] = true;
                    if (entry.hardenedOff) item["hardenedOff"] = true;
                    if (entry.httpsOnlyOff) item["httpsOnlyOff"] = true;
                    if (!entry.userAgent.empty()) item["userAgent"] = entry.userAgent;
                    if (!entry.webFonts.empty()) item["webFonts"] = entry.webFonts;
                    if (entry.readerAlways) item["readerAlways"] = true;
                    if (entry.compatibility) item["compatibility"] = true;
                    sites[site] = std::move(item);
                }
                return sites;
            }()},
            {"autoFill", autoFill}, {"formHistory", formHistory}, {"autoFillAddresses", [&] {
                json addresses = json::array();
                for (const auto& address : autoFillAddresses) {
                    json item = {{"id", address.id}, {"added", address.added}};
                    for (const auto& [name, field] : AutoFillAddressFields())
                        if (!(address.*field).empty()) item[name] = address.*field;
                    addresses.push_back(std::move(item));
                }
                return addresses;
            }()},
            {"autoplay", autoplay}, {"userAgent", FindUserAgentPreset(userAgent).id}, {"webFonts", webFonts}, {"webApps", [&] {
                json apps = json::array();
                for (const auto& app : webApps) {
                    apps.push_back({{"id", app.id}, {"name", app.name}, {"startURL", app.startURL},
                        {"scope", app.scope}, {"launcher", app.launcher}});
                    if (app.focusMode) apps.back()["focusMode"] = true;
                }
                return apps;
            }()},
            {"interfaceStyle", interfaceStyle}, {"searchEngine", searchEngine}, {"searchEngineFallback", searchEngineFallback},
            {"customEngines", [&] {
                json list = json::object();
                for (const auto& [id, engine] : customEngines) {
                    list[id] = {{"name", engine.name}, {"keyword", engine.keyword}, {"address", engine.address}};
                    if (!engine.suggestions.empty()) list[id]["suggestions"] = engine.suggestions;
                }
                return list;
            }()},
            {"openTabFirst", openTabFirst}, {"searchSuggestions", searchSuggestions}, {"downloadFolder", downloadFolder}, {"askDownloadPlace", askDownloadPlace}, {"askAfterCrash", askAfterCrash}, {"typedRedirects", [&] {
                json list = json::array();
                for (const auto& redirect : typedRedirects)
                    list.push_back({{"url", redirect.url}, {"target", redirect.target}, {"title", redirect.title},
                        {"visits", redirect.visits}, {"visited", redirect.visited}, {"exact", redirect.exact}});
                return list;
            }()},
            {"privateSearchEngine", privateSearchEngine}, {"bangs", bangs}, {"bangsAI", bangsAI}, {"commandPicks", [&] {
                json picks = json::object();
                for (const auto& [command, prefixes] : commandPicks)
                    for (const auto& [prefix, pick] : prefixes) picks[command][prefix] = json::array({pick.count, pick.last});
                return picks;
            }()},
            {"addedCommands", [&] {
                json added = json::object();
                const auto give = [&](const char* part, const std::map<std::string, std::string>& from, bool byCommand) {
                    for (const auto& [name, value] : from)
                        if (commands::AddedIn2027(byCommand ? name : value)) added[part][name] = value;
                };
                give("keys", shortcuts.keys, true);
                give("policies", shortcuts.policies, true);
                give("strokes", mouse.strokes, false);
                give("buttons", mouse.buttons, false);
                return added;
            }()},
            {"shortcuts", {{"keys", shortcuts.keys}, {"policies", shortcuts.policies}}},
            {"siteZoom", siteZoom}, {"unpinnedExtensions", unpinnedExtensions}, {"extensionActionAreas", extensionActionAreas},
            {"trustedCertificates", trusted}, {"sitePermissions", [&] {
                json sites = json::object();
                for (const auto& [permission, origins] : sitePermissions)
                    for (const auto& [origin, allowed] : origins) {
                        const int64_t until = SitePermissionUntil(permission, origin);
                        if (until > 0) sites[permission][origin] = {{"allowed", allowed}, {"until", until}};
                        else sites[permission][origin] = allowed;
                    }
                return sites;
            }()},
            {"protocolHandlers", handlers}, {"declinedProtocolHandlers", declinedProtocolHandlers},
            {"externalApplications", externalApplications},
            {"mcp", {{"enabled", mcpEnabled}, {"port", mcpPort}, {"network", !mcpLocalOnly}, {"privateWindows", mcpPrivateWindows},
                {"automation", automationAllowed}, {"token", mcpToken}, {"askClients", mcpAskClients},
                {"approvedClients", mcpApprovedClients}}},
            {"extensions", {{"developerMode", extensionDeveloperMode}}},
            // Without indentation: a third smaller (history is most of it),
            // written in full on every save (#218).
            {"setupDone", setupDone}, {"h264NoticeOff", h264NoticeOff}, {"videoHelp", videoHelp},
            {"services", {{"enabled", services.enabled}, {"acceptedSchema", services.acceptedSchema}, {"off", services.off}}},
            {"updates", {{"check", checkForUpdates}, {"lastCheck", lastUpdateCheck}}}};
        if (pinsKept) {
            saved["pins"] = EncodePins(pins);
            saved["pinsJoined"] = pinsJoined;
            if (!pinsWithoutContainer.empty()) saved["pinsWithoutContainer"] = pinsWithoutContainer;
        }
        if (!earlierContainerNames.empty()) saved["earlierContainerNames"] = earlierContainerNames;
        if (spaceThemesLost) saved["spaceThemesLost"] = true;
        if (!lostSettings.empty()) saved["lostSettings"] = lostSettings;
        if (!newerSettings.empty())
            if (auto newer = json::parse(newerSettings, nullptr, false); newer.is_object())
                for (const auto& [name, value] : newer.items())
                    if (!saved.contains(name) && !WrittenApart(name)) saved[name] = value;
        // Estimate the large parts of a save. Base64 uses four bytes per
        // three input bytes. A visit in seconds normally takes 10 digits,
        // a visit in microseconds 16, plus separators and any paired IDs.
        // The actual size checks below still apply to the encoded text.
        size_t bytes = (kMaxSessionStateTotal - stateBudget + 2) / 3 * 4;
        for (const auto& page : history)
            bytes += page.url.size() + page.title.size() + 96 + 11 * page.earlier.size()
                + 17 * page.visitTimes.size() + 21 * page.visitTransitions.size() + 36 * page.visitReferrers.size();
        if (bytes >= 65536) {
            // Allow for settings and per-tab metadata, including legacy tabs.
            size_t extra = 8192;
            for (const auto& window : windows) extra += 160 * window.tabs.size();
            data.reserve(std::min(kMaxProfileFile, bytes + std::max(extra, bytes / 16)));
        }
        ProfileSerializer(data).dump(saved, false, false, 0);
    }
    // Keep just one history row in the JSON tree at a time. The rest
    // of the object is already encoded, including its closing brace.
    data.pop_back();
    if (count) data += R"(,"saves":)" + std::to_string(count);
    if (!syncReceipt.empty()) data += R"(,"syncReceipt":)" + json(syncReceipt).dump();
    data += R"(,"history":[)";
    if (!history.empty()) {
        std::string entry;
        auto writer = ProfileSerializer(entry);
        for (const auto& page : history) {
            // Text that was cut within a letter does not stop the saving.
            entry.clear();
            writer.dump(EncodePage(page), false, false, 0);
            // The oldest visits go before the profile could not be saved at all.
            if (data.size() + entry.size() + 3 > kMaxProfileFile) break;
            if (data.back() != '[') data += ',';
            data += entry;
        }
    }
    data += "]}";
    if (data.size() > kMaxProfileFile) throw std::runtime_error("Profile is too large");
    return data;
}

// Takes the passwords out of the addresses in a copy's history and typed
// redirects. The copies are for a broken profile: all else in the file stays
// as it is, its date too, and one that cannot be read or written is left alone.
static void CleanCopy(const std::filesystem::path& copy)
{
    try {
        const auto time = std::filesystem::last_write_time(copy);
        nlohmann::json document;
        {
            std::ifstream in(copy, std::ios::binary);
            document = nlohmann::json::parse(in);
        }
        bool changed = false;
        const auto clean = [&](const char* list, std::initializer_list<const char*> names) {
            const auto items = document.find(list);
            if (items == document.end() || !items->is_array()) return;
            for (auto& item : *items) {
                if (!item.is_object()) continue;
                for (const auto* name : names) {
                    const auto value = item.find(name);
                    if (value == item.end() || !value->is_string()) continue;
                    const auto& text = value->get_ref<const std::string&>();
                    if (std::string_view(name) == "title" && item.value("url", std::string()) != text) continue;
                    auto stored = WithoutUserInfo(text);
                    if (stored == text) continue;
                    *value = std::move(stored);
                    changed = true;
                }
            }
        };
        // The title first: only one that is the address itself.
        clean("history", {"title", "url"});
        clean("typedRedirects", {"url", "target"});
        if (!changed) return;
        WriteFileAtomically(copy, document.dump(-1, ' ', false, json::error_handler_t::replace));
        std::filesystem::last_write_time(copy, time);
    } catch (const std::exception&) { }
}
bool Profile::Save(const std::filesystem::path& path, std::string& error, int64_t now, bool copies) const
{
    error.clear();
    std::string data;
    try {
        std::filesystem::create_directories(path.parent_path());
        // The file this one replaces stays as the newest copy (#93).
        if (!copies) {
            WriteFileAtomically(path, Serialize());
            return true;
        }
        const SavingLock lock(path, std::chrono::milliseconds(0));
        const auto count = SaveCount(path, saves, true);
        data = Serialize(count);
        WriteFileAtomically(path, data, true, count);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    // The day's first save is kept for a few days too: a file written
    // seconds before a power cut can be lost with the newest one. A copy
    // that cannot be written does not fail the save.
    try {
        auto daily = path.parent_path() / DailyPrefix(path);
        daily += Stamp(now, false);
        daily += path.extension();
        std::error_code ignored;
        if (!Stamp(now, false).empty() && !std::filesystem::exists(daily, ignored)) {
            WriteFileAtomically(daily, data);
            auto copies = Backups(path);
            size_t kept = 0;
            for (const auto& copy : copies) {
                if (copy == PreviousCopy(path)) continue;
                if (++kept > kDailyBackups) std::filesystem::remove(copy, ignored);
            }
        }
    } catch (const std::exception&) { }
    // The copies made before still have the passwords this one was cleaned of.
    if (cleanCopies && cleanCopies->exchange(false)) {
        for (const auto& copy : Backups(path)) CleanCopy(copy);
    }
    return true;
}
static bool RecordVisit(Profile& profile, const PageRecord& page, int64_t micros, bool download = false, uint32_t transition = 0, int64_t referrer = 0)
{
    if (SyncAuthorizationURL(page.url)) return false;
    if (download) transition = 7;
    const bool counts = transition != 4 && transition != 7 && transition != 8 && transition != 9;
    if (page.url.rfind("https://", 0) != 0 && page.url.rfind("http://", 0) != 0) return false;
    if (page.url.size() > 65536 || page.title.size() > 65536 || page.url.find('\0') != std::string::npos) return false;
    auto record = page;
    record.url = WithoutUserInfo(page.url);
    if (record.title == page.url) record.title = record.url;
    int visits = 0;
    bool countKnown = false;
    std::string oldTitle;
    std::vector<int64_t> times;
    std::vector<std::pair<int64_t, uint32_t>> transitions;
    std::vector<std::pair<int64_t, int64_t>> referrers;
    auto& history = profile.history;
    history.erase(std::remove_if(history.begin(), history.end(), [&](const auto& old) {
        if (old.url != record.url) return false;
        visits = std::max(visits, HistoryVisitCount(old));
        countKnown |= old.visitCountKnown;
        if (oldTitle.empty()) oldTitle = old.title;
        auto oldTimes = HistoryVisitTimes(old);
        times.insert(times.end(), oldTimes.begin(), oldTimes.end());
        transitions.insert(transitions.end(), old.visitTransitions.begin(), old.visitTransitions.end());
        referrers.insert(referrers.end(), old.visitReferrers.begin(), old.visitReferrers.end());
        return true;
    }), history.end());
    times.push_back(micros);
    if (download && !oldTitle.empty()) record.title = std::move(oldTitle);
    if (transition) transitions.emplace_back(micros, transition);
    record.visitTransitions = std::move(transitions);
    SetHistoryVisitTimes(record, std::move(times));
    // Only those of visits still retained.
    if (referrer > 0 && referrer != micros) referrers.emplace_back(micros, referrer);
    std::erase_if(referrers, [&](const auto& visit) {
        return std::find(record.visitTimes.begin(), record.visitTimes.end(), visit.first) == record.visitTimes.end();
    });
    record.visitReferrers = std::move(referrers);
    record.visits = std::min(visits + (counts ? 1 : 0), 1000000);
    record.visitCountKnown = countKnown || !counts;
    record.bar = false;
    const auto newer = [](const auto& a, const auto& b) { return a.visited > b.visited; };
    // Imported and legacy histories can arrive unsorted. Normally just one
    // record moves, ahead of ties as with the old stable sort.
    if (!std::is_sorted(history.begin(), history.end(), newer))
        std::stable_sort(history.begin(), history.end(), newer);
    const auto position = std::lower_bound(history.begin(), history.end(), record, newer);
    history.insert(position, std::move(record));
    if (history.size() > 2000) history.resize(2000);
    return true;
}
bool Profile::Visit(const PageRecord& page)
{
    return RecordVisit(*this, page, HistoryNowMicroseconds());
}
bool Profile::VisitWithTransition(const PageRecord& page, uint32_t transition, int64_t referrer)
{
    return RecordVisit(*this, page, HistoryNowMicroseconds(), false, transition <= 9 ? transition : 0, referrer);
}
bool Profile::VisitWithTransitionAt(const PageRecord& page, uint32_t transition, int64_t micros)
{
    return micros > 0 && RecordVisit(*this, page, micros, false, transition <= 9 ? transition : 0);
}
bool Profile::RememberExtensionActionArea(const std::string& id, const std::string& area)
{
    if (id.empty() || id.size() > 255 || (area != "navbar" && area != "menupanel" && area != "tabstrip" && area != "personaltoolbar"))
        return false;
    return extensionActionAreas.try_emplace(id, unpinnedExtensions.contains(id) ? "menupanel" : area).second;
}

std::string Profile::ExtensionActionArea(const std::string& id) const
{
    if (unpinnedExtensions.contains(id)) return "menupanel";
    auto it = extensionActionAreas.find(id);
    return it == extensionActionAreas.end() ? "navbar" : it->second;
}

bool Profile::SetExtensionActionPinned(const std::string& id, bool pinned)
{
    if (id.empty() || id.size() > 255 || (ExtensionActionArea(id) != "menupanel") == pinned) return false;
    if (pinned) unpinnedExtensions.erase(id);
    else unpinnedExtensions.insert(id);
    extensionActionAreas[id] = pinned ? "navbar" : "menupanel";
    return true;
}

void Profile::ApplySearchSettings() const
{
    // By name, as the menus list them.
    std::vector<SearchEngine> own;
    for (const auto& [id, engine] : customEngines) own.push_back(AsSearchEngine(engine));
    std::sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    SetCustomSearchEngines(std::move(own));
    SetSearchEngine(searchEngine, searchEngineFallback);
    SetPrivateSearchEngine(privateSearchEngine);
    bangs::Configure(bangs, bangsAI);
}

std::string Profile::SaveCustomEngine(CustomEngine engine)
{
    if (auto wrong = CheckCustomEngine(engine, customEngines); !wrong.empty()) return wrong;
    if (!customEngines.contains(engine.id)) {
        if (customEngines.size() >= kMaxCustomEngines) return "There are too many search engines. Remove one first.";
        engine.id = "custom:" + autofill::NewID();
    }
    const auto id = engine.id;
    customEngines[id] = std::move(engine);
    ApplySearchSettings();
    return {};
}

bool Profile::RemoveCustomEngine(const std::string& id)
{
    if (!customEngines.erase(id)) return false;
    if (searchEngineFallback == id) searchEngineFallback = Profile().searchEngineFallback;
    if (searchEngine == id) searchEngine = searchEngineFallback;
    if (privateSearchEngine == id) privateSearchEngine.clear();
    ApplySearchSettings();
    return true;
}

bool Profile::ChooseSearchEngine(const std::string& id)
{
    if (searchEngine == id) return false;
    const auto available = SearchEngines();
    if (std::none_of(available.begin(), available.end(), [&](const auto& engine) { return engine.id == id; })) return false;
    if (!searchEngine.starts_with("extension:")) searchEngineFallback = searchEngine;
    searchEngine = id;
    SetSearchEngine(searchEngine, searchEngineFallback);
    return true;
}

bool Profile::ForgetExtensionSearchEngine(const std::string& identifier)
{
    return searchEngine == "extension:" + identifier && ChooseSearchEngine(searchEngineFallback);
}

void Profile::RecordCleanedTabs(std::vector<CleanedTab> tabs, int64_t now)
{
    for (auto& page : tabs) {
        if (page.record != TabRecord::Allowed || page.url.empty() || page.url == "about:blank" || page.url.size() > 65536 || page.title.size() > 65536
            || page.url.find('\0') != std::string::npos || SyncAuthorizationURL(page.url)) continue;
        // Only the address, the title, the space and the container: a cleaned tab comes back as a new page.
        // The same address twice (in two containers): a second apart, which tells them apart (ArchiveID).
        int64_t time = now;
        for (auto last = recentlyCleaned.rbegin(); last != recentlyCleaned.rend();)
            if (last->url == page.url && last->visited == time) { --time; last = recentlyCleaned.rbegin(); } else ++last;
        recentlyCleaned.push_back({page.url, page.title, time});
        recentlyCleaned.back().closedPlace = PlaceIn(page.space, page.container);
    }
    // So much that an older version has room for it beside the other settings it doesn't know.
    size_t kept = 0, bytes = 0;
    for (auto page = recentlyCleaned.rbegin(); page != recentlyCleaned.rend() && kept < kMaxRecentlyCleaned; ++page, ++kept)
        if ((bytes += page->url.size() + page->title.size() + 100) > (1 << 20)) break;
    recentlyCleaned.erase(recentlyCleaned.begin(), recentlyCleaned.end() - static_cast<std::ptrdiff_t>(kept));
}

std::optional<PageRecord> Profile::TakeCleanedTab(std::string_view id)
{
    const auto found = std::find_if(recentlyCleaned.begin(), recentlyCleaned.end(), [&](const auto& page) { return ArchiveID(page) == id; });
    if (found == recentlyCleaned.end() || !spacelock::MayShow(*this, *found)) return std::nullopt;
    auto page = std::move(*found);
    recentlyCleaned.erase(found);
    return page;
}

size_t Profile::ClearCleanedTabs()
{
    return std::erase_if(recentlyCleaned, [&](const auto& page) { return spacelock::MayShow(*this, page); });
}

bool Profile::ForgetContainers(const std::function<bool(uint32_t)>& gone)
{
    const auto was = [&](const PageRecord& page) { return ContainerOf(page) && gone(ContainerOf(page)); };
    size_t removed = std::erase_if(recentlyCleaned, was);
    for (auto& session : closedSessions) removed += std::erase_if(session.tabs, was);
    std::erase_if(closedSessions, [](const ClosedSession& session) { return session.tabs.empty(); });
    removed += std::erase_if(containerProxies, [&](const auto& entry) { return gone(entry.first); });
    removed += std::erase_if(spaceContainers, [&](const auto& entry) { return entry.second && gone(entry.second); });
    removed += std::erase_if(earlierContainerNames, [&](const auto& entry) { return gone(entry.second); });
    return removed;
}

std::string ArchiveID(const PageRecord& page)
{
    uint64_t hash = 1469598103934665603u;
    for (const unsigned char c : std::to_string(page.visited) + " " + page.url) hash = (hash ^ c) * 1099511628211u;
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
    return text;
}

WindowSession ReopenedWindow(std::vector<PageRecord> tabs)
{
    WindowSession session;
    // Of the tab before: a group's tabs are side by side.
    std::vector<ClosedPlace::Group> before;
    std::vector<uint32_t> numbers;
    for (size_t i = 0; i < tabs.size(); ++i) {
        const ClosedPlace place = tabs[i].closedPlace ? *tabs[i].closedPlace : ClosedPlace {};
        session.containers.push_back(place.container);
        session.tabSpaces.push_back(place.space);
        if (place.selected) session.selected = i;
        // Pinned tabs come first, as everywhere.
        if (place.pinned && session.pinned == i) {
            ++session.pinned;
            session.pinTargets.push_back(place.pinTarget);
            session.pinTitles.push_back(place.pinTitle);
            uint32_t folder = 0;
            if (place.pinFolder) {
                const WindowSession::PinFolder wanted { place.pinFolder->title, place.pinFolder->icon, place.pinFolder->color };
                const auto same = std::find(session.pinFolders.begin(), session.pinFolders.end(), wanted);
                folder = static_cast<uint32_t>(same - session.pinFolders.begin()) + 1;
                if (same == session.pinFolders.end()) session.pinFolders.push_back(wanted);
            }
            session.pinFolderOf.push_back(folder);
        }
        const auto groups = place.pinned ? std::vector<ClosedPlace::Group> {} : place.groups;
        size_t shared = 0;
        while (shared < groups.size() && shared < before.size() && groups[shared] == before[shared]) ++shared;
        numbers.resize(shared);
        for (size_t depth = shared; depth < groups.size(); ++depth) {
            session.groups.push_back({ groups[depth].title, groups[depth].color, false, numbers.empty() ? 0 : numbers.back() });
            numbers.push_back(static_cast<uint32_t>(session.groups.size()));
        }
        session.tabGroups.push_back(numbers.empty() ? 0 : numbers.back());
        before = groups;
    }
    // As a saved window without spaces.
    if (std::all_of(session.tabSpaces.begin(), session.tabSpaces.end(), [](const std::string& space) { return space.empty(); }))
        session.tabSpaces.clear();
    session.tabs = std::move(tabs);
    return session;
}

void Profile::RecordClosedSession(std::vector<PageRecord> tabs, bool window, size_t index, uint64_t* batch)
{
    // Use the same limits as the on-disk tab decoder. A large page title
    // or a window with too many tabs must not make the profile unreadable.
    constexpr size_t mostTabs = 512, mostCloses = 25, mostSessions = 4096;
    if (window && tabs.size() > mostTabs) {
        // In parts, the first of them on top.
        for (size_t start = (tabs.size() - 1) / mostTabs * mostTabs;; start -= mostTabs) {
            const auto first = tabs.begin() + static_cast<std::ptrdiff_t>(start);
            RecordClosedSession({std::make_move_iterator(first), std::make_move_iterator(tabs.end())}, true, index);
            tabs.erase(first, tabs.end());
            if (!start) return;
        }
    }
    std::erase_if(tabs, [](const auto& page) { return !Storable(page.url, page.title); });
    if (tabs.empty() || tabs.size() > mostTabs || UINT64_MAX - lastClosedSessionID < 2 + (window ? tabs.size() : 0)) return;
    // Closed windows can contain hundreds of tabs. Reserve at most 1 MiB
    // of URL and title text for this optional part of the profile.
    constexpr size_t textLimit = 1024 * 1024;
    size_t bytes = 0;
    for (auto& page : tabs) {
        if (page.closedPlace) page.closedPlace = CheckedPlace(*page.closedPlace);
        page.byForgetting = false; // The person opens it again.
        bytes += page.url.size() + page.title.size() + PlaceBytes(page);
    }
    if (bytes > textLimit) return;
    uint64_t together = 0;
    if (batch && !window && tabs.size() == 1) {
        size_t members = 0;
        for (auto it = closedSessions.rbegin(); *batch && it != closedSessions.rend() && it->batch == *batch; ++it) ++members;
        // A new one also when something else closed in between, or it is full:
        // each is one item of the profile file.
        if (!members || members >= mostTabs) *batch = ++lastClosedSessionID;
        together = *batch;
    }
    size_t firstKept = closedSessions.size(), closes = 1;
    uint64_t current = together;
    while (firstKept && closedSessions.size() - firstKept < mostSessions - 1) {
        const auto& session = closedSessions[firstKept - 1];
        const bool same = session.batch && session.batch == current;
        if (!same && closes == mostCloses) break;
        for (const auto& tab : session.tabs)
            bytes += tab.url.size() + tab.title.size() + PlaceBytes(tab);
        if (bytes > textLimit) break;
        --firstKept;
        if (!same) ++closes;
        current = session.batch;
    }
    closedSessions.erase(closedSessions.begin(), closedSessions.begin() + static_cast<std::ptrdiff_t>(firstKept));
    const auto sessionID = ++lastClosedSessionID;
    if (window) {
        for (auto& tab : tabs) tab.closedWindowTabID = ++lastClosedSessionID;
    }
    closedSessions.push_back({sessionID, static_cast<int64_t>(std::time(nullptr)), std::move(tabs), window, index, together});
    LimitClosedTabStates(closedSessions);
}

std::optional<ClosedSession> Profile::TakeClosedSession(std::string_view id)
{
    if (closedSessions.empty()) return std::nullopt;
    auto wanted = closedSessions.back().id;
    if (!id.empty()) {
        auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), wanted);
        if (error != std::errc() || end != id.data() + id.size() || id.front() == '0') return std::nullopt;
    }
    for (auto it = closedSessions.begin(); it != closedSessions.end(); ++it) {
        if (wanted == it->id) {
            auto result = std::move(*it);
            closedSessions.erase(it);
            return result;
        }
        if (!it->window) continue;
        auto tab = std::find_if(it->tabs.begin(), it->tabs.end(), [&](const PageRecord& page) {
            return page.closedWindowTabID == wanted;
        });
        if (tab == it->tabs.end()) continue;
        ClosedSession result { wanted, it->time, {}, false, static_cast<size_t>(tab - it->tabs.begin()) };
        result.tabs.push_back(std::move(*tab));
        it->tabs.erase(tab);
        if (it->tabs.empty()) closedSessions.erase(it);
        return result;
    }
    return std::nullopt;
}

size_t Profile::ForgetClosedPages(const std::function<bool(const PageRecord&, int64_t)>& matches)
{
    size_t removed = 0;
    std::erase_if(closedSessions, [&](ClosedSession& session) {
        removed += std::erase_if(session.tabs, [&](const PageRecord& tab) { return matches(tab, session.time); });
        // A kept tab's back/forward list (#627) can hold the forgotten
        // pages too: it goes, the tab reopens at its address alone.
        for (auto& tab : session.tabs) {
            std::string().swap(tab.sessionState);
            // So can the address it was pinned with (#818).
            if (!tab.closedPlace || tab.closedPlace->pinTarget.empty() || !matches({tab.closedPlace->pinTarget, {}}, session.time)) continue;
            auto place = *tab.closedPlace;
            place.pinTarget.clear();
            place.pinTitle.clear();
            tab.closedPlace = CheckedPlace(std::move(place));
        }
        return session.tabs.empty();
    });
    // Recently Cleaned (#633) holds closed pages too.
    removed += std::erase_if(recentlyCleaned, [&](const PageRecord& page) { return matches(page, page.visited); });
    // So do the tabs sent here that wait for a window (#725).
    removed += ForgetSentTabs([&](const sync::SentTab& tab) { return matches({tab.url, tab.title}, tab.sent); });
    return removed;
}

bool Profile::ReceiveSentTab(sync::SentTab tab)
{
    const auto same = [&](const sync::SentTab& other) { return other.id == tab.id; };
    if (tab.id.empty() || tab.id.size() > 64 || !sync::CanSendTab(tab.url)
        || std::find(doneSentTabs.begin(), doneSentTabs.end(), tab.id) != doneSentTabs.end()
        || std::any_of(sentTabs.begin(), sentTabs.end(), same)) return false;
    sentTabs.push_back(std::move(tab));
    return true;
}

bool Profile::SentTabOpened(const std::string& id)
{
    return ForgetSentTabs([&](const sync::SentTab& tab) { return tab.id == id; }) > 0;
}

size_t Profile::ForgetSentTabs(const std::function<bool(const sync::SentTab&)>& matches)
{
    const size_t removed = std::erase_if(sentTabs, [&](const sync::SentTab& tab) {
        if (!matches(tab)) return false;
        doneSentTabs.push_back(tab.id);
        return true;
    });
    if (doneSentTabs.size() > kMaxDoneSentTabs) doneSentTabs.erase(doneSentTabs.begin(), doneSentTabs.end() - kMaxDoneSentTabs);
    return removed;
}

bool Profile::ForgetVisitsBetween(int64_t start, int64_t end, std::vector<std::string>& removed,
    const std::function<bool(const std::string& url)>& selected)
{
    bool changed = ForgetClosedPages([&](const PageRecord& page, int64_t time) {
        return time >= start / 1000000 && time <= end / 1000000 && (!selected || selected(page.url));
    }) != 0;
    changed |= std::erase_if(typedRedirects, [&](const auto& redirect) {
        return redirect.visited >= start / 1000000 && redirect.visited <= end / 1000000
            && (!selected || selected(redirect.url) || selected(redirect.target));
    }) != 0;
    changed |= darkPageSites.ForgetBetween(start / 1000000, end / 1000000, [&](const std::string& host) {
        return !selected || selected("https://" + host + "/");
    });
    history.erase(std::remove_if(history.begin(), history.end(), [&](PageRecord& page) {
        if (selected && !selected(page.url)) return false;
        auto times = HistoryVisitTimes(page);
        const size_t before = times.size();
        int counted = 0;
        auto inRange = [&](int64_t time) { return time >= start && time <= end; };
        for (auto time : times) if (inRange(time)) {
            bool known = false, counts = false;
            for (const auto& visit : page.visitTransitions) if (visit.first == time) {
                known = true;
                counts |= visit.second != 4 && visit.second != 7 && visit.second != 8 && visit.second != 9;
            }
            if (!known || counts) ++counted;
        }
        times.erase(std::remove_if(times.begin(), times.end(), inRange), times.end());
        if (times.size() == before) return false;
        changed = true;
        if (times.empty()) {
            removed.push_back(page.url);
            return true;
        }
        std::erase_if(page.visitTransitions, [&](const auto& visit) { return inRange(visit.first); });
        SetHistoryVisitTimes(page, std::move(times));
        page.visits = std::max(page.visitCountKnown ? 0 : 1, page.visits - counted);
        return false;
    }), history.end());
    std::stable_sort(history.begin(), history.end(), [](const PageRecord& a, const PageRecord& b) { return a.visited > b.visited; });
    return changed;
}
bool Profile::Visit(const PageRecord& page, int64_t now)
{
    return RecordVisit(*this, page, HistoryMicroseconds(now));
}
bool Profile::VisitDownload(const PageRecord& page, int64_t startedMicros)
{
    return startedMicros > 0 && RecordVisit(*this, page, startedMicros, true);
}
bool Profile::SetDownloadTitle(const std::string& url, int64_t startedMicros, const std::string& filename)
{
    if (filename.empty() || filename.size() > 65536) return false;
    const auto stored = WithoutUserInfo(url);
    for (auto& page : history) {
        if (page.url != stored || !page.title.empty()) continue;
        if (std::find(page.visitTransitions.begin(), page.visitTransitions.end(), std::pair<int64_t, uint32_t>{startedMicros, 7})
            == page.visitTransitions.end()) continue;
        page.title = filename;
        return true;
    }
    return false;
}
void MarkForgotten(WindowSession& window, const std::string& site)
{
    for (auto& tab : window.tabs)
        if (RegistrableDomain(tab.url) == site) tab.byForgetting = true;
}

size_t Profile::ForgetSiteHistory(const std::string& site)
{
    if (site.empty()) return 0;
    darkPageSites.Forget([&](const std::string& host) { return RegistrableDomain(host) == site; });
    ForgetClosedPages([&](const PageRecord& page, int64_t) { return RegistrableDomain(page.url) == site; });
    for (auto& window : windows) MarkForgotten(window, site);
    std::erase_if(typedRedirects, [&](const auto& redirect) {
        return RegistrableDomain(redirect.url) == site || RegistrableDomain(redirect.target) == site;
    });
    const size_t before = history.size();
    history.erase(std::remove_if(history.begin(), history.end(), [&](const PageRecord& page) {
        return RegistrableDomain(page.url) == site;
    }), history.end());
    return before - history.size();
}

bool Profile::ForgetSite(const std::string& site)
{
    if (site.empty()) return false;
    const auto ofSite = [&](const std::string& text) { return RegistrableDomain(text) == site; };
    bool changed = siteShields.erase(site) > 0;
    changed |= crossSiteCookieSites.erase(site) > 0;
    changed |= contentBlockingOff.erase(site) > 0;
    changed |= fingerprintingOff.erase(site) > 0;
    for (auto& [permission, origins] : sitePermissions)
        changed |= std::erase_if(origins, [&](const auto& entry) { return ofSite(entry.first); }) > 0;
    changed |= std::erase_if(sitePermissions, [](const auto& entry) { return entry.second.empty(); }) > 0;
    changed |= std::erase_if(siteZoom, [&](const auto& entry) { return ofSite(entry.first); }) > 0;
    changed |= std::erase_if(pageTweaks, [&](const auto& entry) { return ofSite(entry.first); }) > 0;
    changed |= std::erase_if(passwordNever, ofSite) > 0;
    changed |= std::erase_if(neverSuggest, ofSite) > 0;
    changed |= std::erase_if(translation.neverSites, ofSite) > 0;
    // Energy Saver's keep-awake list (#626).
    changed |= std::erase_if(keepAwakeSites, ofSite) > 0;
    changed |= std::erase_if(protocolHandlers, [&](const auto& entry) {
        return entry.second.kind == "web" && (ofSite(entry.second.origin) || ofSite(entry.second.target));
    }) > 0;
    for (auto& [scheme, targets] : declinedProtocolHandlers) changed |= std::erase_if(targets, ofSite) > 0;
    changed |= std::erase_if(declinedProtocolHandlers, [](const auto& entry) { return entry.second.empty(); }) > 0;
    for (auto& [scheme, origins] : externalApplications) changed |= std::erase_if(origins, ofSite) > 0;
    changed |= std::erase_if(externalApplications, [](const auto& entry) { return entry.second.empty(); }) > 0;
    // Its container rules (#635) name the site too.
    changed |= std::erase_if(containerRules, [&](const ContainerRule& rule) { return ofSite(rule.host); }) > 0;
    // A pinned site's unread count switched off (#632).
    changed |= std::erase_if(tabPreferences.unreadBadgesOff, ofSite) > 0;
    // Muted (#730), opened at start (#728), and link rules about it (#715).
    changed |= std::erase_if(mutedSites, ofSite) > 0;
    changed |= std::erase_if(autoPictureInPicture.offSites, ofSite) > 0;
    changed |= std::erase_if(darkPages.offSites, ofSite) > 0;
    changed |= darkPageSites.Forget(ofSite);
    changed |= std::erase_if(startPages, ofSite) > 0;
    changed |= std::erase_if(linkRouting.rules, [&](const routing::Rule& rule) {
        auto host = rule.match == routing::Match::Any ? std::string() : rule.text.substr(0, rule.text.find('/'));
        if (host.starts_with("*.")) host.erase(0, 2);
        return !host.empty() && ofSite(host);
    }) > 0;
    changed |= std::erase_if(linkRouting.rewrites, [&](const routing::HostRewrite& rewrite) { return ofSite(rewrite.from) || ofSite(rewrite.to); }) > 0;
    // The live folders that list from it (#737).
    changed |= std::erase_if(liveFolders, [&](const live::Folder& folder) { return ofSite(live::PageURL(folder)); }) > 0;
    return changed;
}

void Profile::ClearHistory()
{
    history.clear();
    closedSessions.clear();
    recentlyCleaned.clear();
    commandPicks.clear();
    typedRedirects.clear();
    darkPageSites.Clear();
    ForgetSentTabs([](const auto&) { return true; });
    // Where Back and Forward of the saved windows' tabs lead is history too
    // (#915). An open window saves its tabs' lists again, emptied.
    for (auto& window : windows)
        for (auto& tab : window.tabs) std::string().swap(tab.sessionState);
}

bool Profile::NeverSuggest(std::string_view address)
{
    auto host = address.find("://") == std::string_view::npos ? std::string(address) : AddressHost(address);
    if (host.starts_with("www.")) host.erase(0, 4);
    if (host.empty() || host.size() > 255 || neverSuggest.size() >= 10000
        || host.find_first_of("/?#@ \t\n") != std::string::npos || host.find('\0') != std::string::npos) return false;
    return neverSuggest.insert(std::move(host)).second;
}

bool Profile::RemoveSuggestion(const std::string& url)
{
    size_t removed = std::erase_if(history, [&](const auto& page) { return page.url == url; });
    removed += std::erase_if(typedRedirects, [&](const auto& redirect) { return redirect.Opens() == url || redirect.target == url || redirect.url == url; });
    return removed > 0;
}

bool Profile::OpenedOverHttps(std::string_view url) const
{
    const auto host = AddressHost(url);
    return !host.empty() && std::any_of(history.begin(), history.end(), [&](const auto& page) {
        return page.url.starts_with("https://") && AddressHost(page.url) == host;
    });
}

bool Profile::RememberTypedRedirect(TypedRedirect redirect, int64_t now)
{
    redirect.url = WithoutUserInfo(redirect.url);
    redirect.target = WithoutUserInfo(redirect.target);
    const auto known = std::find_if(typedRedirects.begin(), typedRedirects.end(), [&](const auto& entry) { return entry.url == redirect.url; });
    if (redirect.target.empty()) {
        // It stays on its own site now.
        if (known == typedRedirects.end()) return false;
        typedRedirects.erase(known);
        return true;
    }
    if (redirect.url.size() > 8192 || redirect.target.size() > 8192 || !LeavesSite(redirect.url, redirect.target)) return false;
    // A query can carry a token of that one visit: it is not kept.
    if (const auto query = redirect.target.find_first_of("?#"); query != std::string::npos) {
        redirect.exact = redirect.target[query] == '#';
        redirect.target.resize(query);
    }
    redirect.title = DisplayText(redirect.title, 1024);
    const bool same = known != typedRedirects.end() && known->target == redirect.target;
    // Only a title for one that is known; without a visit nothing is new.
    if (redirect.visits <= 0) {
        if (!same || redirect.title.empty() || known->title == redirect.title) return false;
        known->title = std::move(redirect.title);
        return true;
    }
    if (same && redirect.title.empty()) redirect.title = known->title;
    redirect.visits = known == typedRedirects.end() ? 1 : std::min(known->visits + 1, 1000000);
    redirect.visited = now;
    if (known != typedRedirects.end()) typedRedirects.erase(known);
    typedRedirects.insert(typedRedirects.begin(), std::move(redirect));
    if (typedRedirects.size() > kMaxTypedRedirects) typedRedirects.resize(kMaxTypedRedirects);
    return true;
}

size_t Profile::ForgetVisitsSince(int64_t since, int64_t until)
{
    const auto within = [&](int64_t time) { return time >= since && time <= until; };
    std::erase_if(typedRedirects, [&](const auto& redirect) { return within(redirect.visited); });
    std::erase_if(closedSessions, [&](const ClosedSession& session) { return within(session.time); });
    // Tabs closed as unused then (#633).
    std::erase_if(recentlyCleaned, [&](const PageRecord& page) { return within(page.visited); });
    // Tabs other devices sent here since then that wait for a window (#725).
    ForgetSentTabs([&](const sync::SentTab& tab) { return within(tab.sent); });
    // What was typed to choose commands then goes too (#631).
    for (auto command = commandPicks.begin(); command != commandPicks.end();) {
        std::erase_if(command->second, [&](const auto& pick) { return within(pick.second.last); });
        command = command->second.empty() ? commandPicks.erase(command) : std::next(command);
    }
    size_t forgotten = 0;
    history.erase(std::remove_if(history.begin(), history.end(), [&](PageRecord& page) {
        auto times = HistoryVisitTimes(page);
        const size_t before = times.size();
        int counted = 0;
        for (auto time : times) if (within(time / 1000000)) {
            bool known = false, counts = false;
            for (const auto& visit : page.visitTransitions) if (visit.first == time) {
                known = true;
                counts |= visit.second != 4 && visit.second != 7 && visit.second != 8 && visit.second != 9;
            }
            if (!known || counts) ++counted;
        }
        times.erase(std::remove_if(times.begin(), times.end(), [&](int64_t time) { return within(time / 1000000); }), times.end());
        const int removed = static_cast<int>(before - times.size());
        if (!removed) return false; // Unknown legacy dates remain unknown.
        forgotten += removed;
        if (times.empty()) return true;
        SetHistoryVisitTimes(page, std::move(times));
        page.visits = std::max(page.visitCountKnown ? 0 : 1, page.visits - counted);
        return false;
    }), history.end());
    std::stable_sort(history.begin(), history.end(), [](const PageRecord& a, const PageRecord& b) { return a.visited > b.visited; });
    return forgotten;
}
void Profile::AddBookmark(const PageRecord& page, bool bar)
{
    if (const auto* existing = bookmarks.FindURL(page.url)) {
        if (bar && !bookmarks.OnBar(page.url)) bookmarks.Move(existing->id, kBookmarksBarFolder, kBookmarkEnd);
        return;
    }
    bookmarks.Add(page, bar ? kBookmarksBarFolder : kOtherBookmarksFolder, kBookmarkEnd, std::time(nullptr));
}
size_t Profile::ImportHistory(const std::vector<PageRecord>& pages, bool* changed)
{
    if (changed) *changed = false;
    std::map<std::string, size_t> known;
    for (size_t i = 0; i < history.size(); ++i) known.emplace(history[i].url, i);
    std::set<std::string> addedURLs;
    bool updated = false;
    for (const auto& page : pages) {
        if (page.url.rfind("https://", 0) != 0 && page.url.rfind("http://", 0) != 0) continue;
        if (page.url.size() > 65536 || page.title.size() > 65536 || page.url.find('\0') != std::string::npos) continue;
        const auto url = WithoutUserInfo(page.url);
        if (auto found = known.find(url); found != known.end()) {
            // A page visited in both keeps the later visit and the larger count.
            auto& existing = history[found->second];
            const auto before = existing;
            auto times = HistoryVisitTimes(existing);
            auto importedTimes = HistoryVisitTimes(page);
            times.insert(times.end(), importedTimes.begin(), importedTimes.end());
            existing.visitTransitions.insert(existing.visitTransitions.end(), page.visitTransitions.begin(), page.visitTransitions.end());
            SetHistoryVisitTimes(existing, std::move(times));
            if (existing.visitCountKnown || page.visitCountKnown) {
                existing.visits = std::max(HistoryVisitCount(existing), HistoryVisitCount(page));
                existing.visitCountKnown = true;
            } else existing.visits = std::clamp(std::max(existing.visits, page.visits), 0, 1000000);
            if (existing.title.empty()) existing.title = page.title;
            updated |= before.visited != existing.visited || before.visits != existing.visits
                || before.title != existing.title || before.earlier != existing.earlier || before.visitTimes != existing.visitTimes
                || before.visitTransitions != existing.visitTransitions || before.visitCountKnown != existing.visitCountKnown;
            continue;
        }
        PageRecord record{url, page.title, page.visited, false, std::clamp(page.visits, 0, 1000000)};
        record.visitTransitions = page.visitTransitions;
        record.visitCountKnown = page.visitCountKnown;
        SetHistoryVisitTimes(record, HistoryVisitTimes(page));
        known.emplace(record.url, history.size());
        addedURLs.insert(record.url);
        history.push_back(std::move(record));
    }
    if (!updated && addedURLs.empty()) return 0;
    std::stable_sort(history.begin(), history.end(), [](const PageRecord& a, const PageRecord& b) { return a.visited > b.visited; });
    if (history.size() > 2000) history.resize(2000);
    // Count only the imported pages that were kept.
    size_t kept = 0;
    for (const auto& page : history) kept += addedURLs.count(page.url);
    if (changed) *changed = updated || kept;
    return kept;
}
}
