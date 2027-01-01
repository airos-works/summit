#include "TabHygiene.h"

#include "Address.h"
#include "PrivacyStats.h"

#include <cctype>
#include <ctime>
#include <map>
#include <tuple>

namespace summit {

namespace {

bool WebPage(std::string_view url)
{
    return url.starts_with("https://") || url.starts_with("http://");
}

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& character : lower) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return lower;
}

bool Digit(char character)
{
    return character >= '0' && character <= '9';
}

// A count: one to six digits, optionally "+", not a year.
bool ParseCount(std::string_view digits, int& count)
{
    if (!digits.empty() && digits.back() == '+') digits.remove_suffix(1);
    if (digits.empty() || digits.size() > 6) return false;
    int value = 0;
    for (char character : digits) {
        if (!Digit(character)) return false;
        value = value * 10 + (character - '0');
    }
    if (value >= 1900 && value <= 2100) return false;
    count = value;
    return true;
}

std::string_view TrimView(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

// Title segments are separated by one of these, with spaces around.
constexpr std::string_view kSeparators[] = { " - ", " | ", " \xE2\x80\x93 ", " \xE2\x80\x94 ", " \xC2\xB7 ", " \xE2\x80\xA2 " };

struct Segment {
    std::string_view text;
    std::string_view separator; // the one before it (empty for the first)
};

std::vector<Segment> Segments(std::string_view title)
{
    std::vector<Segment> segments;
    std::string_view separator;
    size_t start = 0;
    for (size_t i = 0; i < title.size();) {
        std::string_view found;
        for (auto candidate : kSeparators)
            if (title.substr(i).starts_with(candidate)) { found = candidate; break; }
        if (found.empty()) { ++i; continue; }
        segments.push_back({ title.substr(start, i - start), separator });
        separator = found;
        i += found.size();
        start = i;
    }
    segments.push_back({ title.substr(start), separator });
    return segments;
}

std::string Join(const std::vector<Segment>& segments, size_t skip)
{
    std::string title;
    for (size_t i = 0; i < segments.size(); ++i) {
        if (i == skip) continue;
        if (!title.empty()) title += segments[i].separator.empty() ? std::string_view(" - ") : segments[i].separator;
        title += segments[i].text;
    }
    return title;
}

// "4 unread", "4 unread messages", "2 new", "2 new messages": a segment
// that is only a count of unread things.
bool CountSegment(std::string_view segment, int& count)
{
    segment = TrimView(segment);
    size_t digits = 0;
    while (digits < segment.size() && (Digit(segment[digits]) || (digits && segment[digits] == '+'))) ++digits;
    if (!digits || digits >= segment.size() || segment[digits] != ' ' || !ParseCount(segment.substr(0, digits), count)) return false;
    const auto rest = Lower(TrimView(segment.substr(digits + 1)));
    if (rest == "unread" || rest.starts_with("unread ")) return true;
    if (rest == "new") return true;
    for (std::string_view noun : { "message", "notification", "email", "e-mail", "mail", "item", "post", "update", "reply", "replies",
             "conversation", "chat", "alert" })
        if (rest.starts_with(std::string("new ") + std::string(noun))) return true;
    return false;
}

} // namespace

PinnedClose ParsePinnedClose(std::string_view name)
{
    if (name == "unload") return PinnedClose::Unload;
    if (name == "close") return PinnedClose::Close;
    return PinnedClose::Reset;
}

const char* PinnedCloseName(PinnedClose policy)
{
    switch (policy) {
    case PinnedClose::Unload: return "unload";
    case PinnedClose::Close: return "close";
    case PinnedClose::Reset: break;
    }
    return "reset";
}

CloseAction DecideTabClose(bool pinned, PinnedClose policy, bool unloaded, bool atPinnedPage)
{
    if (!pinned || policy == PinnedClose::Close) return CloseAction::Close;
    if (policy == PinnedClose::Unload) return unloaded ? CloseAction::Close : CloseAction::Unload;
    return unloaded && atPinnedPage ? CloseAction::Close : CloseAction::Reset;
}

bool LeavesPinnedSite(std::string_view page, std::string_view destination)
{
    if (!WebPage(page) || !WebPage(destination)) return false;
    auto site = [](std::string_view url) {
        auto domain = RegistrableDomain(url);
        return domain.empty() ? AddressHost(url) : domain;
    };
    const auto from = site(page), to = site(destination);
    return !from.empty() && !to.empty() && from != to;
}

UnreadTitle ParseUnreadTitle(std::string_view text)
{
    UnreadTitle result { 0, std::string(text) };
    std::string_view title = TrimView(text);
    if (title.empty()) return result;
    // "(3) Inbox", "[12] Chat", "(99+) Feed".
    if (title.front() == '(' || title.front() == '[') {
        const char close = title.front() == '(' ? ')' : ']';
        const size_t end = title.find(close);
        int count = 0;
        if (end != std::string_view::npos && end + 1 < title.size() && title[end + 1] == ' '
            && ParseCount(title.substr(1, end - 1), count)) {
            result.count = count;
            result.title = std::string(TrimView(title.substr(end + 1)));
            return result;
        }
    }
    // "• Chat", "● Chat": unread, no number.
    for (std::string_view dot : { "\xE2\x80\xA2 ", "\xE2\x97\x8F " })
        if (title.starts_with(dot)) {
            result.count = kUnreadDot;
            result.title = std::string(TrimView(title.substr(dot.size())));
            return result;
        }
    auto segments = Segments(title);
    // "Inbox (3) - Mail": a count at the end of the first segment.
    if (auto first = TrimView(segments.front().text); !first.empty() && first.back() == ')') {
        const size_t open = first.rfind('(');
        int count = 0;
        if (open != std::string_view::npos && open > 0 && first[open - 1] == ' '
            && ParseCount(first.substr(open + 1, first.size() - open - 2), count)) {
            result.count = count;
            segments.front().text = TrimView(first.substr(0, open));
            result.title = Join(segments, segments.size());
            return result;
        }
    }
    // "Mail | 4 unread", "2 new messages - Chat".
    for (size_t i = 0; i < segments.size(); ++i) {
        int count = 0;
        if (!CountSegment(segments[i].text, count)) continue;
        result.count = count;
        if (segments.size() > 1) {
            if (i == 0) segments[1].separator = {};
            result.title = Join(segments, i);
        } else result.title.clear();
        return result;
    }
    return result;
}

std::string UnreadBadgeText(int count)
{
    if (count <= 0) return {};
    return count > 99 ? "99+" : std::to_string(count);
}

int64_t TabUseNow()
{
    return static_cast<int64_t>(std::time(nullptr));
}

int CloseUnusedHours(int stored)
{
    for (int choice : kCloseUnusedChoices)
        if (choice == stored) return choice;
    return 0;
}

// Whether its time may close it.
static bool Ages(const HygieneTab& tab)
{
    return tab.record == TabRecord::Allowed || tab.record == TabRecord::Never;
}

bool CleanUpCandidate(const HygieneTab& tab)
{
    return Ages(tab) && !tab.pinned && !tab.grouped && !tab.tiled && !tab.audible && !tab.capturing && !tab.shown;
}

std::vector<int64_t> TabsToCleanUp(const std::vector<HygieneTab>& tabs, int64_t now, int64_t maxAge)
{
    return DueTabs(tabs, now, maxAge, CleanUpCandidate);
}

int64_t NextCleanUpTime(const std::vector<HygieneTab>& tabs, int64_t maxAge)
{
    return NextDueTime(tabs, maxAge, CleanUpCandidate);
}

// The tabs by the hours that count for them.
static std::map<int, std::vector<HygieneTab>> ByHours(const std::vector<HygieneTab>& tabs, int hours, const SpaceMap& spaces)
{
    std::map<int, std::vector<HygieneTab>> lists;
    const auto ordered = OrderedSpaces(spaces, {});
    for (const auto& tab : tabs) {
        const int own = ResolveSpace(ordered, tab.space).space.hours;
        if (const int counts = own < 0 ? hours : own; counts > 0) lists[counts].push_back(tab);
    }
    return lists;
}

std::vector<int64_t> TabsToCleanUp(const std::vector<HygieneTab>& tabs, int64_t now, int hours, const SpaceMap& spaces)
{
    std::vector<int64_t> ids;
    for (const auto& [counts, list] : ByHours(tabs, hours, spaces))
        for (const auto id : TabsToCleanUp(list, now, int64_t(counts) * 3600)) ids.push_back(id);
    return ids;
}

int64_t NextCleanUpTime(const std::vector<HygieneTab>& tabs, int hours, const SpaceMap& spaces)
{
    int64_t next = 0;
    for (const auto& [counts, list] : ByHours(tabs, hours, spaces))
        if (const auto due = NextCleanUpTime(list, int64_t(counts) * 3600); due && (!next || due < next)) next = due;
    return next;
}

std::vector<int64_t> TabsToClear(const std::vector<HygieneTab>& tabs, const std::string& space)
{
    std::vector<int64_t> ids;
    for (const auto& tab : tabs)
        if (tab.record != TabRecord::Undecided && tab.space == space && !tab.pinned && !tab.audible && !tab.capturing && !tab.shown) ids.push_back(tab.id);
    return ids;
}

int SmallWindowHours(int stored)
{
    return std::find(std::begin(kSmallWindowChoices), std::end(kSmallWindowChoices), stored) != std::end(kSmallWindowChoices) ? stored : 0;
}

static bool SmallWindowIdle(const HygieneTab& window)
{
    return Ages(window) && !window.audible && !window.capturing && !window.shown;
}

std::vector<int64_t> SmallWindowsToClose(const std::vector<HygieneTab>& windows, int64_t now, int hours)
{
    return DueTabs(windows, now, int64_t(hours) * 3600, SmallWindowIdle);
}

int64_t NextSmallWindowClose(const std::vector<HygieneTab>& windows, int hours)
{
    return NextDueTime(windows, int64_t(hours) * 3600, SmallWindowIdle);
}

int64_t CleanUpDelay(int64_t due, int64_t now)
{
    if (!due) return -1;
    return std::clamp<int64_t>(due - now, 1, 3600);
}

std::string DuplicateKey(std::string_view url)
{
    if (url.empty() || url == "about:blank") return {};
    std::string_view base = url;
    if (const size_t hash = url.find('#'); hash != std::string_view::npos) {
        const auto fragment = url.substr(hash + 1);
        if (!fragment.starts_with("/") && !fragment.starts_with("!/")) base = url.substr(0, hash);
    }
    std::string key(base);
    // Scheme and host without case.
    if (const size_t scheme = key.find("://"); scheme != std::string::npos) {
        size_t end = key.find_first_of("/?", scheme + 3);
        if (end == std::string::npos) end = key.size();
        for (size_t i = 0; i < end; ++i) key[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[i])));
    }
    // The trailing "/" of the path, before any query, or at the very end.
    if (const size_t query = key.find('?'); query != std::string::npos) {
        if (query > 0 && key[query - 1] == '/' && key.find("://") + 3 < query - 1) key.erase(query - 1, 1);
    } else if (key.size() > 1 && key.back() == '/' && key.find('#') == std::string::npos)
        key.pop_back();
    return key;
}

std::vector<int64_t> DuplicateTabs(const std::vector<HygieneTab>& tabs)
{
    auto kept = [](const HygieneTab& tab) { return tab.pinned || tab.tiled || tab.audible || tab.capturing || tab.shown; };
    // Better first: pinned, tiled, audible or capturing, shown, most recent.
    auto rank = [](const HygieneTab& tab) {
        return std::make_tuple(!tab.pinned, !tab.tiled, !(tab.audible || tab.capturing), !tab.shown, -tab.lastUsed);
    };
    using Key = std::tuple<std::string, uint32_t, bool>;
    std::map<Key, std::vector<const HygieneTab*>> sets;
    std::vector<Key> order;
    for (const auto& tab : tabs) {
        const Key key { DuplicateKey(tab.url), tab.container, tab.record == TabRecord::Never };
        if (std::get<0>(key).empty()) continue;
        auto& set = sets[key];
        if (set.empty()) order.push_back(key);
        set.push_back(&tab);
    }
    std::vector<int64_t> closing;
    for (const auto& key : order) {
        auto& set = sets[key];
        if (set.size() < 2) continue;
        std::stable_sort(set.begin(), set.end(), [&](const HygieneTab* a, const HygieneTab* b) { return rank(*a) < rank(*b); });
        for (size_t i = 1; i < set.size(); ++i)
            if (!kept(*set[i])) closing.push_back(set[i]->id);
    }
    // In window order.
    std::vector<int64_t> ordered;
    for (const auto& tab : tabs)
        if (std::find(closing.begin(), closing.end(), tab.id) != closing.end()) ordered.push_back(tab.id);
    return ordered;
}

std::vector<int64_t> SortedTabs(const std::vector<HygieneTab>& tabs, TabSort by)
{
    auto key = [by](const HygieneTab& tab) {
        if (by == TabSort::Title) return std::make_tuple(Lower(tab.title), std::string(), tab.url);
        auto site = RegistrableDomain(tab.url);
        auto host = AddressHost(tab.url);
        if (site.empty()) site = host.empty() ? "\x7F" + tab.url : host;
        return std::make_tuple(site, host, tab.url);
    };
    // Each bucket (a group's tabs, or the ungrouped ones) is sorted within
    // the places its tabs have; pinned and tiled tabs stay where they are.
    std::map<int64_t, std::vector<size_t>> buckets;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (!tabs[i].pinned && !tabs[i].tiled) buckets[tabs[i].grouped ? tabs[i].group : 0].push_back(i);
    std::vector<int64_t> result;
    for (const auto& tab : tabs) result.push_back(tab.id);
    for (auto& [group, places] : buckets) {
        (void)group;
        auto members = places;
        std::stable_sort(members.begin(), members.end(), [&](size_t a, size_t b) { return key(tabs[a]) < key(tabs[b]); });
        for (size_t i = 0; i < places.size(); ++i) result[places[i]] = tabs[members[i]].id;
    }
    return result;
}

std::string AddressLines(const std::vector<std::string>& urls)
{
    std::string text;
    for (const auto& url : urls) {
        if (url.empty()) continue;
        if (!text.empty()) text += '\n';
        text += url;
    }
    return text;
}

PreviewClick ParsePreviewClick(std::string_view name)
{
    if (name == "alt") return PreviewClick::Alt;
    if (name == "off") return PreviewClick::Off;
    return PreviewClick::Shift;
}

const char* PreviewClickName(PreviewClick click)
{
    switch (click) {
    case PreviewClick::Alt: return "alt";
    case PreviewClick::Off: return "off";
    case PreviewClick::Shift: break;
    }
    return "shift";
}

} // namespace summit
