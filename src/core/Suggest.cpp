#include "Address.h"
#include "SpaceLock.h"
#include "Suggest.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <functional>

namespace summit {
namespace {
std::string Lower(std::string_view text)
{
    std::string result(text);
    for (auto& character : result) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return result;
}

// Views into the lowercased URL. Keep the path in its original case for completion.
struct Parts {
    std::string_view scheme, authority;
    std::string path;
    size_t pathStart;

    bool Split(std::string_view address, std::string_view original, bool needPath)
    {
        size_t start;
        if (address.starts_with("https://")) start = 8;
        else if (address.starts_with("http://")) start = 7;
        else return false;
        scheme = address.substr(0, start);
        pathStart = address.find_first_of("/?#", start);
        authority = address.substr(start, pathStart - start);
        if (authority.empty() || authority.find('@') != std::string_view::npos) return false;
        if (needPath) {
            path.clear();
            if (pathStart == std::string_view::npos || address[pathStart] != '/') path += '/';
            if (pathStart != std::string_view::npos) path.append(original.substr(pathStart));
        }
        return true;
    }
};

std::string_view WithoutWWW(std::string_view authority)
{
    return authority.starts_with("www.") ? authority.substr(4) : authority;
}

// A bookmark without visits still counts, as a page visited once recently.
constexpr double kBookmarkWeight = 100;

std::vector<std::string> Words(std::string_view text)
{
    std::vector<std::string> words;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        size_t end = i;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        if (end > i) words.push_back(Lower(text.substr(i, end - i)));
        i = end;
    }
    return words;
}
}

double Frecency(const PageRecord& page, int64_t now)
{
    const double visits = std::max(1, page.visits);
    const double days = page.visited ? std::max<int64_t>(0, now - page.visited) / 86400.0 : 365;
    const double weight = days < 4 ? 100 : days < 14 ? 70 : days < 31 ? 50 : days < 90 ? 30 : 10;
    return visits * weight;
}

namespace {
// Keep the searchable text and URL parts in scratch storage across pages.
struct SearchText : Parts {
    std::array<char, 256> lower;
    std::string url, haystack;
    std::string_view site;

    SearchText()
    {
        for (size_t i = 0; i < lower.size(); ++i)
            lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(i)));
    }

    bool Set(const PageRecord& page, bool needPath)
    {
        url.resize(page.url.size());
        std::transform(page.url.begin(), page.url.end(), url.begin(), [&](unsigned char c) { return lower[c]; });
        if (!Split(url, page.url, needPath)) return false;
        site = WithoutWWW(authority);
        return true;
    }

    void SetHaystack(const std::string& title)
    {
        haystack = site;
        if (pathStart == std::string_view::npos || url[pathStart] != '/') haystack += '/';
        if (pathStart != std::string_view::npos) haystack.append(url, pathStart);
        haystack += '\n';
        for (unsigned char c : title) haystack += lower[c];
    }
};

// Each scan sees at most one key per input page. Store 1-based indices into
// the result vector instead of allocating a hash node for every matching URL.
// Allocate on first hit, with at least one empty slot per two possible keys.
class MatchIndex {
public:
    explicit MatchIndex(size_t pages) : fCapacity(pages + pages / 2 + 1) {}

    template<class KeyAt>
    size_t FindOrAdd(std::string_view key, size_t count, KeyAt keyAt)
    {
        if (fSlots.empty()) fSlots.resize(fCapacity);
        auto slot = std::hash<std::string_view>{}(key) % fCapacity;
        while (auto index = fSlots[slot]) {
            if (keyAt(index - 1) == key) return index - 1;
            if (++slot == fCapacity) slot = 0;
        }
        fSlots[slot] = count + 1;
        return count;
    }

private:
    size_t fCapacity;
    std::vector<size_t> fSlots;
};

class InlineCompletion {
public:
    InlineCompletion(std::string_view typed, bool enabled, size_t pages) : fTyped(typed), fIndex(pages)
    {
        if (!enabled || typed.empty() || typed.size() > 2048
            || std::any_of(typed.begin(), typed.end(), [](unsigned char c) { return std::isspace(c); })) return;
        fWanted = Lower(typed);
        if (fWanted.starts_with("https://")) fScheme = "https://";
        else if (fWanted.starts_with("http://")) fScheme = "http://";
        fWanted.erase(0, fScheme.size());
        if (fWanted.starts_with('/')) fWanted.clear();
        fSlash = fWanted.find('/');
        fWWW = fWanted.starts_with("www.");
    }

    bool NeedsPath() const { return fSlash != std::string::npos; }
    bool Active() const { return !fWanted.empty(); }

    void Add(const SearchText& text, double weight)
    {
        if (!fScheme.empty() && fScheme != text.scheme) return;
        const auto shown = fWWW ? text.authority : text.site;
        if (fSlash == std::string::npos) {
            if (!shown.starts_with(fWanted)) return;
            fCompletion = shown;
            fCompletion += '/';
        } else {
            const std::string_view wanted(fWanted);
            if (shown != wanted.substr(0, fSlash)) return;
            const auto prefix = wanted.substr(fSlash);
            if (text.path.size() <= prefix.size()) return;
            for (size_t i = 0; i < prefix.size(); ++i)
                if (text.lower[static_cast<unsigned char>(text.path[i])] != prefix[i]) return;
            auto end = text.path.find('/', prefix.size());
            if (end != std::string::npos) ++end;
            else end = std::min(text.path.find_first_of("?#", prefix.size()), text.path.size());
            if (end <= prefix.size()) return;
            fCompletion = shown;
            fCompletion.append(text.path, 0, end);
        }
        const auto index = fIndex.FindOrAdd(fCompletion, fGroups.size(), [&](size_t i) { return Key(fGroups[i]); });
        if (index == fGroups.size()) {
            fGroups.push_back({fKeys.size(), fCompletion.size()});
            fKeys += fCompletion;
        }
        auto& group = fGroups[index];
        group.weight += weight;
        if (weight > group.best) {
            group.best = weight;
            group.https = text.scheme == "https://";
            group.restoreWWW = shown.size() != text.authority.size();
        }
    }

    Autofill Result() const
    {
        // The old ordered map broke equal-weight, equal-length ties lexically.
        const Group* winner = nullptr;
        for (const auto& group : fGroups) {
            if (!winner || group.weight > winner->weight
                || (group.weight == winner->weight && (group.length < winner->length
                    || (group.length == winner->length && Key(group) < Key(*winner)))))
                winner = &group;
        }
        if (!winner || winner->length <= fWanted.size()) return {};
        const auto key = Key(*winner);
        std::string url = winner->https ? "https://" : "http://";
        if (winner->restoreWWW) url += "www.";
        url += key;
        return {std::string(fTyped).append(key.substr(fWanted.size())), std::move(url)};
    }

private:
    struct Group {
        size_t start, length;
        double weight = 0, best = -1;
        bool https = false, restoreWWW = false;
    };
    // Offsets remain valid when appending another completion reallocates fKeys.
    std::string_view Key(const Group& group) const
    {
        return std::string_view(fKeys).substr(group.start, group.length);
    }
    std::string_view fTyped, fScheme;
    std::string fWanted, fCompletion;
    size_t fSlash = std::string::npos;
    bool fWWW = false;
    MatchIndex fIndex;
    std::string fKeys;
    std::vector<Group> fGroups;
};

struct RankedPage {
    const PageRecord* page;
    const std::string* title;
    Suggestion::Kind kind;
    double score;
    size_t order;
};

double MatchWeight(SearchText& text, const std::string& title, const std::vector<std::string>& words)
{
    const bool sitePrefix = text.site.starts_with(words.front());
    if (words.size() == 1 && sitePrefix) return 4;
    text.SetHaystack(title);
    bool boundary = false;
    for (const auto& word : words) {
        const size_t found = text.haystack.find(word);
        if (found == std::string::npos) return 0;
        if (!found || !std::isalnum(static_cast<unsigned char>(text.haystack[found - 1]))) boundary = true;
    }
    if (sitePrefix) return 4;
    return boundary ? 1.5 : 1;
}
}

bool NeverSuggested(const std::set<std::string>& never, std::string_view host)
{
    if (never.empty()) return false;
    if (const auto port = host.rfind(':'); port != std::string_view::npos && !host.ends_with(']')) host = host.substr(0, port);
    for (;;) {
        if (never.contains(std::string(host))) return true;
        const auto dot = host.find('.');
        if (dot == std::string_view::npos) return false;
        host.remove_prefix(dot + 1);
    }
}

AddressMatches MatchAddress(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, size_t limit, bool complete, const std::set<std::string>& never)
{
    const auto total = history.size() + bookmarks.size();
    InlineCompletion inlineCompletion(typed, complete, total);
    const auto words = limit ? Words(typed) : std::vector<std::string>{};
    if (words.empty() && !inlineCompletion.Active()) return {};

    SearchText text;
    std::vector<RankedPage> matches;
    MatchIndex seen(total);
    const auto scan = [&](const std::vector<PageRecord>& pages, Suggestion::Kind kind) {
        for (const auto& page : pages) {
            if (!text.Set(page, inlineCompletion.NeedsPath()) || NeverSuggested(never, text.authority)) continue;
            const double weight = kind == Suggestion::Kind::Bookmark ? kBookmarkWeight : Frecency(page, now);
            if (inlineCompletion.Active()) inlineCompletion.Add(text, weight);
            if (words.empty()) continue;
            const double score = weight * MatchWeight(text, page.title, words);
            if (!score) continue;
            const auto index = seen.FindOrAdd(page.url, matches.size(), [&](size_t i) -> std::string_view {
                return matches[i].page->url;
            });
            if (index == matches.size()) {
                matches.push_back({&page, &page.title, kind, score, matches.size()});
            } else {
                auto& row = matches[index];
                row.score += score;
                if (kind == Suggestion::Kind::Bookmark) row.kind = kind;
                if (row.title->empty()) row.title = &page.title;
            }
        }
    };
    scan(history, Suggestion::Kind::History);
    scan(bookmarks, Suggestion::Kind::Bookmark);

    const auto count = std::min(limit, matches.size());
    std::partial_sort(matches.begin(), matches.begin() + count, matches.end(), [](const auto& a, const auto& b) {
        return a.score == b.score ? a.order < b.order : a.score > b.score;
    });
    AddressMatches result {inlineCompletion.Result(), {}};
    result.pages.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const auto& row = matches[i];
        result.pages.push_back({row.page->url, *row.title, row.kind, row.score});
    }
    return result;
}

bool HasOpenTab(const std::vector<OpenTab>& tabs, int64_t id)
{
    return id && std::any_of(tabs.begin(), tabs.end(), [id](const auto& tab) { return tab.id == id; });
}

void AddOpenTabs(AddressMatches& matches, const std::vector<OpenTab>& tabs, std::string_view typed, size_t limit)
{
    const auto words = Words(typed);
    if (!limit || words.empty() || tabs.empty()) return;
    std::vector<Suggestion> rows;
    for (const auto& tab : tabs) {
        auto url = DisplayAddress(tab.url);
        const auto haystack = Lower(url + "\n" + tab.title);
        if (std::any_of(words.begin(), words.end(), [&](const auto& word) {
            return haystack.find(word) == std::string::npos;
        })) continue;
        rows.push_back({std::move(url), tab.title, Suggestion::Kind::Tab, 0, tab.id, tab.label});
        if (rows.size() == limit) break;
    }
    if (rows.empty()) return;
    const size_t count = rows.size();
    for (auto& page : matches.pages) {
        if (rows.size() == limit) break;
        if (std::none_of(rows.begin(), rows.begin() + count, [&](const auto& row) { return row.url == page.url; }))
            rows.push_back(std::move(page));
    }
    matches.pages = std::move(rows);
}

void DropLockedTabs(std::vector<OpenTab>& tabs, const Profile& profile)
{
    std::erase_if(tabs, [&](const auto& tab) { return !spacelock::MayShow(profile, tab.space); });
}

void AddPlaces(AddressMatches& matches, const Profile& profile, std::string_view typed, size_t limit, const std::string& shown)
{
    const auto words = Words(typed);
    size_t letters = 0;
    for (const auto& word : words) letters += word.size();
    if (letters < 2) return;
    const auto named = [&](const std::string& name) {
        const auto text = Lower(name);
        return std::all_of(words.begin(), words.end(), [&](const auto& word) {
            for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1))
                if (!at || !(std::isalnum(static_cast<unsigned char>(text[at - 1])) || (text[at - 1] & 0x80))) return true;
            return false;
        });
    };
    const auto spaces = OrderedSpaces(profile.spaces, {});
    std::vector<Suggestion> rows;
    const auto add = [&](const std::string& name, Suggestion::Kind kind, std::string label, const std::string& id) {
        if (rows.size() >= std::min(limit, kMaxPlaces) || !named(name)) return;
        Suggestion row{{}, name, kind, 0, 0, std::move(label)};
        row.command = id;
        rows.push_back(std::move(row));
    };
    // A profile without spaces has one that nobody named.
    if (spaces.size() > 1)
        for (const auto& entry : spaces)
            if (entry.id != shown) add(entry.space.name, Suggestion::Kind::Space, {}, entry.id);
    for (const auto& place : PlacePins(profile.pins, spaces))
        if (place.pin.folder && spacelock::MayShow(profile, place))
            add(place.pin.title, Suggestion::Kind::PinFolder, place.space == kFavorites || spaces.size() < 2 ? std::string() : ResolveSpace(spaces, place.space).space.name, place.id);
    auto& pages = matches.pages;
    pages.insert(pages.begin(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    if (pages.size() > limit) pages.resize(limit);
}

Autofill AutofillAddress(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, const std::set<std::string>& never)
{
    return MatchAddress(history, bookmarks, typed, now, 0, true, never).fill;
}

std::vector<Suggestion> SuggestPages(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, size_t limit)
{
    return MatchAddress(history, bookmarks, typed, now, limit, false).pages;
}

std::string ShortAddress(std::string_view url)
{
    // Not the user name and password in front of the host.
    const auto shown = DisplayAddress(url), lower = Lower(shown);
    Parts parts;
    if (!parts.Split(lower, shown, true)) return shown;
    std::string result(WithoutWWW(parts.authority));
    if (parts.path != "/") result += parts.path;
    return result;
}
}
