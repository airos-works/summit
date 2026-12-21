#include "Bangs.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

namespace summit::bangs {
namespace {
// One line of bangs.tsv (tools/bangs.py): triggers, name, template, flags, snap domain.
struct Line {
    std::string_view triggers, name, address, flags, snap;
    bool Has(char flag) const { return flags.find(flag) != std::string_view::npos; }
};

struct Index {
    std::string text;
    // Each trigger and the offset of its line, sorted by trigger.
    std::vector<std::pair<std::string_view, uint32_t>> triggers;
    // Each site (without "www.") and the offset of a line that searches it,
    // sorted; made when a site is first asked for.
    mutable std::once_flag sitesOnce;
    mutable std::vector<std::pair<std::string_view, uint32_t>> sites;
};

std::mutex gLock;
std::function<std::string()> gLoader;
std::shared_ptr<const Index> gIndex;
bool gLoaded = false, gEnabled = true, gAI = true;

std::shared_ptr<Index> Build(std::string text)
{
    auto index = std::make_shared<Index>();
    index->text = std::move(text);
    const std::string_view all(index->text);
    if (all.size() > 16 * 1024 * 1024) return index;
    for (size_t start = 0; start < all.size();) {
        auto end = all.find('\n', start);
        if (end == std::string_view::npos) end = all.size();
        const auto line = all.substr(start, end - start);
        if (const auto tab = line.find('\t'); tab != std::string_view::npos && tab > 0) {
            auto words = line.substr(0, tab);
            while (!words.empty()) {
                const auto space = words.find(' ');
                const auto word = words.substr(0, space);
                if (!word.empty()) index->triggers.emplace_back(word, static_cast<uint32_t>(start));
                if (space == std::string_view::npos) break;
                words.remove_prefix(space + 1);
            }
        }
        start = end + 1;
    }
    // Stable: the list's first bang keeps a trigger two of them name.
    std::stable_sort(index->triggers.begin(), index->triggers.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    return index;
}

// The list and the settings, as one consistent view.
struct State {
    std::shared_ptr<const Index> index;
    bool ai = true;
};

std::optional<State> Current()
{
    std::function<std::string()> loader;
    {
        std::lock_guard lock(gLock);
        if (!gEnabled) return std::nullopt;
        if (gLoaded) return State{gIndex, gAI};
        loader = gLoader;
    }
    // Read outside the lock: a resource can take a moment to load.
    auto built = Build(loader ? loader() : std::string());
    std::lock_guard lock(gLock);
    if (!gLoaded) {
        gIndex = std::move(built);
        gLoaded = true;
    }
    if (!gEnabled) return std::nullopt;
    return State{gIndex, gAI};
}

Line ParseLine(const Index& index, uint32_t offset)
{
    std::string_view rest(index.text);
    rest.remove_prefix(offset);
    rest = rest.substr(0, rest.find('\n'));
    std::string_view fields[5];
    for (auto& field : fields) {
        const auto tab = rest.find('\t');
        field = rest.substr(0, tab);
        if (tab == std::string_view::npos) {
            rest = {};
            break;
        }
        rest.remove_prefix(tab + 1);
    }
    Line line{fields[0], fields[1], fields[2], fields[3], fields[4]};
    if (line.flags.empty()) line.flags = "bep";
    return line;
}

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& c : lower)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return lower;
}

bool Space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string_view TrimView(std::string_view text)
{
    while (!text.empty() && Space(text.front())) text.remove_prefix(1);
    while (!text.empty() && Space(text.back())) text.remove_suffix(1);
    return text;
}

// The query as the bang's flags say: every reserved character escaped
// ("e"), spaces as "+" ("p"); without "e", only what an address cannot hold.
std::string EncodeQuery(std::string_view query, const Line& line)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    const bool all = line.Has('e'), plus = line.Has('p');
    std::string result;
    for (unsigned char c : query) {
        const bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == '-' || c == '_' || c == '.' || c == '~';
        if (c == ' ' && plus) result += '+';
        else if (unreserved || (!all && c > ' ' && c < 127 && std::string_view("\"<>\\^`{|}").find(static_cast<char>(c)) == std::string_view::npos))
            result += static_cast<char>(c);
        else {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result;
}

std::string Replace(std::string_view text, std::string_view with)
{
    constexpr std::string_view token = "{s}";
    std::string result;
    for (size_t start = 0;;) {
        const auto found = text.find(token, start);
        result.append(text.substr(start, found - start));
        if (found == std::string_view::npos) return result;
        result.append(with);
        start = found + token.size();
    }
}

std::optional<Bang> Expand(const Line& line, std::string_view trigger, std::string_view query)
{
    Bang bang{std::string(trigger), std::string(line.name), {}, {}};
    if (line.address.starts_with("?")) {
        if (query.empty() && line.Has('s') && !line.snap.empty()) bang.url = "https://" + std::string(line.snap) + "/";
        else bang.search = std::string(TrimView(Replace(line.address.substr(1), query)));
        return bang;
    }
    std::string address = line.address.starts_with("http://") ? std::string(line.address) : "https://" + std::string(line.address);
    const auto hostStart = address.find("://") + 3;
    const auto hostEnd = address.find_first_of("/?#", hostStart);
    if (query.empty() && line.Has('s') && !line.snap.empty()) {
        bang.url = "https://" + std::string(line.snap);
        if (line.snap.find('/') == std::string_view::npos) bang.url += '/';
    } else if (query.empty() && line.Has('b'))
        bang.url = address.substr(0, hostEnd) + "/";
    else
        bang.url = Replace(address, EncodeQuery(query, line));
    // Never an address without a host.
    if (hostEnd == hostStart || bang.url.size() <= hostStart) return std::nullopt;
    return bang;
}

std::optional<Line> Find(const State& state, std::string_view trigger)
{
    const auto& triggers = state.index->triggers;
    const auto found = std::lower_bound(triggers.begin(), triggers.end(), trigger,
        [](const auto& entry, std::string_view key) { return entry.first < key; });
    if (found == triggers.end() || found->first != trigger) return std::nullopt;
    auto line = ParseLine(*state.index, found->second);
    if (!state.ai && line.Has('a')) return std::nullopt;
    return line;
}
}

namespace {
// The host an address searches, without "www."; empty for a search Kagi runs
// itself and for one whose text would be part of the host.
std::string_view SearchedHost(const Line& line)
{
    auto address = line.address;
    if (address.starts_with('?')) return {};
    if (address.starts_with("http://")) address.remove_prefix(7);
    const auto host = address.substr(0, address.find_first_of("/?#"));
    if (host.find('{') != std::string_view::npos || address.find("{s}") == std::string_view::npos) return {};
    return host.starts_with("www.") ? host.substr(4) : host;
}

const std::vector<std::pair<std::string_view, uint32_t>>& Sites(const Index& index)
{
    std::call_once(index.sitesOnce, [&] {
        const std::string_view all(index.text);
        for (size_t start = 0; start < all.size() && !index.triggers.empty();) {
            const auto line = ParseLine(index, static_cast<uint32_t>(start));
            if (const auto host = SearchedHost(line); !host.empty()) index.sites.emplace_back(host, static_cast<uint32_t>(start));
            const auto end = all.find('\n', start);
            if (end == std::string_view::npos) break;
            start = end + 1;
        }
        std::stable_sort(index.sites.begin(), index.sites.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    });
    return index.sites;
}
}

void SetListLoader(std::function<std::string()> load)
{
    std::lock_guard lock(gLock);
    gLoader = std::move(load);
    gIndex.reset();
    gLoaded = false;
}

void Configure(bool enabled, bool aiAnswers)
{
    std::lock_guard lock(gLock);
    gEnabled = enabled;
    gAI = aiAnswers;
}

bool Enabled()
{
    std::lock_guard lock(gLock);
    return gEnabled;
}

std::optional<Bang> Resolve(std::string_view input, const Reserved& reserved)
{
    const auto text = TrimView(input);
    if (text.size() < 2 || text.size() > 65536 || text.find('!') == std::string_view::npos) return std::nullopt;
    std::optional<State> state;
    for (size_t start = 0; start < text.size();) {
        while (start < text.size() && Space(text[start])) ++start;
        size_t end = start;
        while (end < text.size() && !Space(text[end])) ++end;
        const auto word = text.substr(start, end - start);
        if (word.size() > 1 && word.front() == '!' && word.size() <= 64) {
            if (!state && !(state = Current())) return std::nullopt;
            const auto trigger = Lower(word.substr(1));
            if (auto line = Find(*state, trigger); line && !(reserved && reserved(word))) {
                const auto before = TrimView(text.substr(0, start)), after = TrimView(text.substr(end));
                std::string query(before);
                if (!before.empty() && !after.empty()) query += ' ';
                query += after;
                if (auto bang = Expand(*line, trigger, query)) return bang;
            }
        }
        start = end;
    }
    return std::nullopt;
}

std::optional<SiteBang> ForHost(std::string_view host)
{
    if (host.size() < 4 || host.size() > 253) return std::nullopt;
    const auto state = Current();
    if (!state) return std::nullopt;
    const auto& sites = Sites(*state->index);
    const auto& triggers = state->index->triggers;
    const auto english = "en." + std::string(host);
    for (const std::string_view name : {host, std::string_view(english)}) {
        // "reddit" rather than "r" (its subreddits) for reddit.com; then an
        // address that looks like a search; then the one with the fewest
        // other parameters (a part of the site); then the shortest trigger.
        const auto label = host.substr(0, host.find('.'));
        std::optional<SiteBang> best;
        std::tuple<int, size_t, size_t> bestRank;
        for (auto it = std::lower_bound(sites.begin(), sites.end(), name, [](const auto& site, std::string_view key) { return site.first < key; });
             it != sites.end() && it->first == name; ++it) {
            const auto line = ParseLine(*state->index, it->second);
            if (!state->ai && line.Has('a')) continue;
            const auto extras = static_cast<size_t>(std::count(line.address.begin(), line.address.end(), '&'));
            // Not a page named by the text ("twitch.tv/{s}") or its summary.
            const auto lower = Lower(line.address);
            const bool search = lower.find("search") != std::string::npos || lower.find("q={s}") != std::string::npos;
            if (!search && (lower.find("url={s}") != std::string::npos || lower.find('?') == std::string::npos || lower.find('?') > lower.find("{s}"))) continue;
            for (auto words = line.triggers; !words.empty();) {
                const auto space = words.find(' ');
                const auto word = words.substr(0, space);
                // Only a trigger that is this line's (an earlier line keeps one both name).
                const auto found = std::lower_bound(triggers.begin(), triggers.end(), word,
                    [](const auto& entry, std::string_view key) { return entry.first < key; });
                const std::tuple rank{(word == label ? 0 : 2) + (search ? 0 : 1), extras, word.size()};
                if (!word.empty() && found != triggers.end() && found->first == word && found->second == it->second && (!best || rank < bestRank)) {
                    best = SiteBang{std::string(word), std::string(line.name)};
                    bestRank = rank;
                }
                if (space == std::string_view::npos) break;
                words.remove_prefix(space + 1);
            }
        }
        if (best) return best;
    }
    return std::nullopt;
}

std::vector<Match> Suggest(std::string_view text, size_t limit)
{
    if (!limit || text.empty() || Space(text.back()) || text.size() > 65536) return {};
    auto start = text.size();
    while (start > 0 && !Space(text[start - 1])) --start;
    const auto word = text.substr(start);
    if (word.size() < 2 || word.front() != '!' || word.size() > 64) return {};
    const auto state = Current();
    if (!state) return {};
    const auto prefix = Lower(word.substr(1));
    const auto& triggers = state->index->triggers;
    std::vector<std::pair<std::string_view, uint32_t>> found;
    for (auto it = std::lower_bound(triggers.begin(), triggers.end(), std::string_view(prefix),
             [](const auto& entry, std::string_view key) { return entry.first < key; });
         it != triggers.end() && it->first.starts_with(prefix); ++it) {
        if (!state->ai && ParseLine(*state->index, it->second).Has('a')) continue;
        found.push_back(*it);
    }
    const auto count = std::min(limit, found.size());
    std::partial_sort(found.begin(), found.begin() + count, found.end(), [](const auto& a, const auto& b) {
        return a.first.size() != b.first.size() ? a.first.size() < b.first.size() : a.first < b.first;
    });
    std::vector<Match> matches;
    for (size_t i = 0; i < count; ++i) {
        const auto line = ParseLine(*state->index, found[i].second);
        std::string host;
        if (line.address.starts_with("?")) host = std::string(line.snap);
        else {
            auto address = line.address;
            if (address.starts_with("http://")) address.remove_prefix(7);
            host = std::string(address.substr(0, address.find_first_of("/?#")));
        }
        if (host.starts_with("www.")) host.erase(0, 4);
        std::string fill(text.substr(0, start));
        fill += '!';
        fill += found[i].first;
        matches.push_back({std::string(found[i].first), std::string(line.name), std::move(host), std::move(fill)});
    }
    return matches;
}
}
