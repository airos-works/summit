#include "TabOrganizer.h"

#include "Address.h"
#include "PrivacyStats.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <tuple>

namespace summit {

namespace {

// One character of UTF-8 at `at`; its length goes to size (1 for a byte
// that starts none, with the value U+FFFD).
char32_t Decode(std::string_view text, size_t at, size_t& size)
{
    const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char first = byte(at);
    size = 1;
    if (first < 0x80) return first;
    const size_t length = first >= 0xF0 && first < 0xF5 ? 4 : first >= 0xE0 ? 3 : first >= 0xC2 ? 2 : 0;
    if (!length || first >= 0xF5 || at + length > text.size()) return 0xFFFD;
    char32_t value = first & (0x7F >> length);
    for (size_t i = 1; i < length; ++i) {
        if ((byte(at + i) & 0xC0) != 0x80) return 0xFFFD;
        value = (value << 6) | (byte(at + i) & 0x3F);
    }
    size = length;
    return value;
}

bool IsSpace(char32_t c)
{
    return c <= 0x20 || c == 0x7F || (c >= 0x80 && c <= 0xA0) || c == 0x1680 || (c >= 0x2000 && c <= 0x200A)
        || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Characters that would let a name disguise itself or draw nothing.
bool Hidden(char32_t c)
{
    return c == 0xFFFD || c == 0xFEFF || (c >= 0x200B && c <= 0x200F && c != 0x200D && c != 0x200C) || (c >= 0x202A && c <= 0x202E)
        || (c >= 0x2060 && c <= 0x206F);
}

bool SkinTone(char32_t c) { return c >= 0x1F3FB && c <= 0x1F3FF; }
bool Regional(char32_t c) { return c >= 0x1F1E6 && c <= 0x1F1FF; }
bool Emoji(char32_t c)
{
    return (c >= 0x1F000 && c <= 0x1FAFF && !Regional(c)) || (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2B00 && c <= 0x2BFF)
        || (c >= 0x2190 && c <= 0x21FF) || (c >= 0x2300 && c <= 0x23FF) || (c >= 0x25A0 && c <= 0x25FF)
        || c == 0x00A9 || c == 0x00AE || c == 0x203C || c == 0x2049 || c == 0x2122 || c == 0x2139 || c == 0x3030
        || c == 0x303D || c == 0x3297 || c == 0x3299;
}

// How many bytes the emoji at `at` takes with everything joined to it; 0
// when there is none.
size_t EmojiLength(std::string_view text, size_t at)
{
    size_t size = 0;
    const char32_t first = Decode(text, at, size);
    size_t end = at + size;
    const auto next = [&](size_t& length) { return end < text.size() ? Decode(text, end, length) : 0; };
    size_t length = 0;
    if ((first >= '0' && first <= '9') || first == '#' || first == '*') {
        if (next(length) == 0xFE0F) end += length;
        return next(length) == 0x20E3 ? end + length - at : 0;
    }
    if (Regional(first)) return Regional(next(length)) ? end + length - at : 0;
    if (!Emoji(first)) return 0;
    while (end < text.size()) {
        const char32_t c = next(length);
        if (c == 0xFE0F || c == 0xFE0E || SkinTone(c) || (c >= 0xE0020 && c <= 0xE007F)) { end += length; continue; }
        if (c != 0x200D) break;
        size_t joined = 0;
        if (end + length >= text.size() || !Emoji(Decode(text, end + length, joined))) break;
        end += length + joined;
    }
    return end - at;
}

bool Letter(char32_t c)
{
    return c < 0x80 ? std::isalnum(static_cast<int>(c)) != 0 : c >= 0xC0 && !IsSpace(c) && !Hidden(c) && !(c >= 0x2000 && c <= 0x2BFF) && c < 0x1F000;
}

bool Web(std::string_view url) { return url.starts_with("https://") || url.starts_with("http://"); }

bool AddressLiteral(std::string_view host)
{
    return host.empty() || host.find(':') != std::string_view::npos || host.front() == '['
        || host.find_first_not_of("0123456789.") == std::string_view::npos;
}

// The site a tab counts under: its registrable domain, or its host where it
// has none (an address, localhost, a name on the local network).
std::string Site(std::string_view url)
{
    if (!Web(url)) return {};
    const auto host = AddressHost(url);
    if (AddressLiteral(host)) return host;
    auto domain = RegistrableDomain(host);
    return domain.empty() ? host : domain;
}

constexpr std::string_view kSeparators[] = { " - ", " | ", " \xE2\x80\x93 ", " \xE2\x80\x94 ", " \xC2\xB7 ", " \xE2\x80\xA2 ", " / ", ": " };

std::vector<std::string> TitleParts(std::string_view title)
{
    std::vector<std::string> parts;
    size_t start = 0;
    const auto add = [&](std::string_view part) {
        auto clean = CleanTabName(part);
        if (!clean.empty()) parts.push_back(std::move(clean));
    };
    for (size_t i = 0; i < title.size();) {
        size_t length = 0;
        for (auto separator : kSeparators)
            if (title.substr(i).starts_with(separator)) { length = separator.size(); break; }
        if (!length) { ++i; continue; }
        add(title.substr(start, i - start));
        start = i += length;
    }
    add(title.substr(start));
    return parts;
}

bool OnlyNumber(std::string_view text)
{
    return text.find_first_not_of("0123456789#.,+()/ ") == std::string_view::npos;
}

} // namespace

std::string CleanTabName(std::string_view typed)
{
    std::string name;
    bool gap = false;
    for (size_t i = 0, size = 0; i < typed.size(); i += size) {
        const char32_t c = Decode(typed, i, size);
        if (IsSpace(c)) { gap = !name.empty(); continue; }
        if (Hidden(c)) continue;
        if (name.size() + size + (gap ? 1 : 0) > kMaxTabName) break;
        if (gap) name += ' ';
        gap = false;
        name += typed.substr(i, size);
    }
    return name;
}

std::string CleanTabIcon(std::string_view typed)
{
    std::string letters;
    int count = 0;
    for (size_t i = 0, size = 0; i < typed.size(); i += size) {
        if (const size_t emoji = EmojiLength(typed, i); emoji) {
            if (letters.empty()) return emoji <= kMaxTabIcon ? std::string(typed.substr(i, emoji)) : std::string();
            break;
        }
        const char32_t c = Decode(typed, i, size);
        if (!Letter(c)) {
            if (letters.empty()) continue;
            break;
        }
        letters += typed.substr(i, size);
        if (++count == 2) break;
    }
    return letters;
}

std::string TabLabel(std::string_view name, std::string_view title, std::string_view url)
{
    return std::string(!name.empty() ? name : !title.empty() ? title : url);
}

std::string SiteName(std::string_view url)
{
    auto site = Site(url);
    if (site.empty() || AddressLiteral(site)) return site;
    if (const size_t dot = site.find('.'); dot != std::string::npos && dot) site.resize(dot);
    if (site.starts_with("xn--")) return Site(url);
    site[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(site[0])));
    return site;
}

std::string SuggestGroupName(const std::vector<TidyTab>& tabs)
{
    if (tabs.empty()) return {};
    // A part every title has, the longest first; with two tabs or more.
    std::string shared;
    if (tabs.size() > 1) {
        for (const auto& candidate : TitleParts(ParseUnreadTitle(tabs[0].title).title)) {
            if (candidate.size() > 40 || candidate.size() <= shared.size() || OnlyNumber(candidate)) continue;
            const bool everywhere = std::all_of(tabs.begin() + 1, tabs.end(), [&](const TidyTab& tab) {
                const auto parts = TitleParts(ParseUnreadTitle(tab.title).title);
                return std::find(parts.begin(), parts.end(), candidate) != parts.end();
            });
            if (everywhere) shared = candidate;
        }
    }
    const auto site = Site(tabs[0].url);
    const bool oneSite = !site.empty() && std::all_of(tabs.begin(), tabs.end(), [&](const TidyTab& tab) { return Site(tab.url) == site; });
    if (!shared.empty()) return shared;
    return oneSite ? SiteName(tabs[0].url) : std::string();
}

std::vector<TidyGroup> PlanTidy(const std::vector<TidyTab>& tabs, const std::vector<std::string>& usedColors)
{
    // Where each site's grouped tabs are, and its loose ones in order.
    std::map<std::string, std::map<int64_t, size_t>> grouped;
    std::map<std::string, std::vector<const TidyTab*>> loose;
    std::vector<std::string> order;
    for (const auto& tab : tabs) {
        const auto site = Site(tab.url);
        if (site.empty()) continue;
        if (tab.group) { ++grouped[site][tab.group]; continue; }
        if (tab.fixed) continue;
        auto& list = loose[site];
        if (list.empty()) order.push_back(site);
        list.push_back(&tab);
    }
    std::vector<TidyGroup> plan;
    std::map<int64_t, size_t> existing; // group -> its place in the plan
    std::set<std::string> used(usedColors.begin(), usedColors.end());
    size_t turn = 0;
    const auto color = [&]() -> std::string {
        static const char* const kColors[] = { "blue", "green", "purple", "orange", "cyan", "pink", "yellow", "red", "grey" };
        for (const char* name : kColors) if (used.insert(name).second) return name;
        return kColors[turn++ % std::size(kColors)];
    };
    for (const auto& site : order) {
        const auto& list = loose[site];
        int64_t home = 0;
        size_t most = 0;
        bool tie = false;
        if (const auto groups = grouped.find(site); groups != grouped.end())
            for (const auto& [group, count] : groups->second) {
                if (count == most) tie = true;
                if (count > most) { home = group; most = count; tie = false; }
            }
        if (tie) continue; // the person split this site on purpose
        if (!home && list.size() < 2) continue;
        TidyGroup* target = nullptr;
        if (home) {
            const auto [place, added] = existing.emplace(home, plan.size());
            if (added) plan.push_back({ home, {}, {}, {} });
            target = &plan[place->second];
        } else {
            std::vector<TidyTab> members;
            for (const auto* tab : list) members.push_back(*tab);
            plan.push_back({ 0, SuggestGroupName(members), color(), {} });
            target = &plan.back();
        }
        for (const auto* tab : list) target->tabs.push_back(tab->id);
    }
    return plan;
}

SwitchToOpen ParseSwitchToOpen(std::string_view name)
{
    if (name == "window") return SwitchToOpen::Window;
    if (name == "all") return SwitchToOpen::Everywhere;
    return SwitchToOpen::Off;
}

const char* SwitchToOpenName(SwitchToOpen choice)
{
    switch (choice) {
    case SwitchToOpen::Window: return "window";
    case SwitchToOpen::Everywhere: return "all";
    case SwitchToOpen::Off: break;
    }
    return "off";
}

int64_t FindOpenTab(const std::vector<LoadedTab>& tabs, std::string_view url, uint32_t container, SwitchToOpen choice)
{
    if (choice == SwitchToOpen::Off || (!Web(url) && !url.starts_with("file://"))) return 0;
    const auto key = DuplicateKey(url);
    if (key.empty()) return 0;
    const LoadedTab* best = nullptr;
    const auto rank = [&](const LoadedTab& tab) { return std::tuple(tab.thisWindow, tab.url == url, tab.lastUsed); };
    for (const auto& tab : tabs) {
        if (tab.container != container || (choice == SwitchToOpen::Window && !tab.thisWindow) || DuplicateKey(tab.url) != key) continue;
        if (!best || rank(tab) > rank(*best)) best = &tab;
    }
    return best ? best->id : 0;
}

} // namespace summit
