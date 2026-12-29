#include "SearchSuggest.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>

namespace summit {
namespace {
constexpr size_t kMaxKnown = 32;
constexpr int64_t kKnownTime = 10 * 60 * 1000;
constexpr int64_t kFirstRefusal = 30 * 1000, kFirstFailure = 10 * 1000, kLongestQuiet = 30 * 60 * 1000;
// Single failures (a lost connection) do not count as trouble.
constexpr int kFailuresAllowed = 2;
constexpr size_t kLongestWord = 32;
constexpr size_t kLongestNumber = 7;

std::string Lower(std::string_view text)
{
    std::string lower(text);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower;
}

// A password or a key: letters of both sizes, digits and signs mixed, as no
// word of a search is, or letters and digits by turns.
// `alone`: the text is this word only. Then sooner, as someone who types slowly
// would have a password's beginning sent at each pause.
bool LooksSecret(std::string_view word, bool alone)
{
    if (word.size() > kLongestWord) return true;
    if (word.size() < (alone ? 4 : 8)) return false;
    bool upper = false, lower = false, digit = false, sign = false;
    int turns = 0, last = 0;
    for (const unsigned char c : word) {
        const int kind = std::isdigit(c) ? 1 : 2;
        if (std::isdigit(c)) digit = true;
        else if (std::isupper(c)) upper = true;
        else if (std::islower(c) || c >= 0x80) lower = true;
        else if (c != '-' && c != '\'' && c != '.' && c != ',') sign = true;
        if (last && kind != last) ++turns;
        last = kind;
    }
    return upper + lower + digit + sign >= 3 || turns >= (alone ? 2 : 4);
}
}

std::string SuggestText(std::string_view typed, const std::function<bool(std::string_view)>& keyword)
{
    const auto text = Trim(typed);
    if (text.empty() || text.size() > kMaxSuggestText) return {};
    const auto address = ResolveAddress(text, keyword);
    // Terms other than the text: another engine's keyword.
    if (!address.search || !address.bang.empty() || address.terms != text) return {};
    const auto space = text.find(' ');
    const auto first = std::string_view(text).substr(0, space);
    if (keyword && keyword(first)) return {};
    // A bang while it is typed, a command, a path.
    if (std::string_view("!/~\\.").find(text.front()) != std::string_view::npos) return {};
    if (text.find("://") != text.npos || text.find('\\') != text.npos || text.find('@') != text.npos) return {};
    for (size_t start = 0; start < text.size();) {
        const auto end = std::min(text.find(' ', start), text.size());
        const auto word = std::string_view(text).substr(start, end - start);
        if (LooksSecret(word, space == text.npos)) return {};
        // An address with a space in it.
        if (const auto slash = word.find('/'); slash != word.npos && word.substr(0, slash).find('.') != word.npos) return {};
        start = end + 1;
    }
    // The digits that follow each other, with only spaces and signs between
    // them: a card's number, a phone's.
    size_t digits = 0;
    for (const unsigned char c : text) {
        if (std::isdigit(c)) {
            if (++digits > kLongestNumber) return {};
        } else if (std::isalpha(c) || c >= 0x80) digits = 0;
    }
    if (space == text.npos) {
        // One word that has begun to be an address.
        if (text.find_first_of(":/.?=&%#[]") != text.npos || text.back() == '!') return {};
        const auto word = Lower(text);
        if (word == "http" || word == "https" || word == "file" || word == "about" || word == "summit" || word == "localhost") return {};
    }
    return text;
}

bool StartsLocalName(const std::vector<PageRecord>& pages, std::string_view word)
{
    const auto start = Lower(word);
    if (start.empty()) return false;
    return std::any_of(pages.begin(), pages.end(), [&](const PageRecord& page) {
        const auto host = Lower(AddressHost(page.url));
        if (!host.starts_with(start) || host.front() == '[') return false;
        if (host.find('.') == host.npos) return true;
        for (const std::string_view end : { ".local", ".lan", ".home", ".internal", ".intranet", ".home.arpa", ".fritz.box" })
            if (host.ends_with(end)) return true;
        return false;
    });
}

std::string SearchSuggestionsNote(const SearchEngine& engine)
{
    if (SuggestURL(engine, "a").empty()) return engine.name + " has no suggestions that Summit can ask for.";
    return "What you type in the address field is sent to " + engine.name + " while you type. Never in private or Tor windows, "
        "and not for addresses or what looks like a password.";
}

std::string SuggestURL(const SearchEngine& engine, std::string_view text)
{
    if (!Lower(engine.suggestTemplate.substr(0, 8)).starts_with("https://") || engine.suggestTemplate.find("{searchTerms}") == std::string::npos)
        return {};
    auto suggest = engine;
    suggest.urlTemplate = engine.suggestTemplate;
    return WebActionURL(suggest.URL(text));
}

bool ReadSuggestions(std::string_view text, std::string_view answer, size_t limit, std::vector<std::string>& searches)
{
    searches.clear();
    if (answer.size() > kMaxSuggestAnswer) return false;
    const auto json = nlohmann::json::parse(answer, nullptr, false);
    if (!json.is_array() || json.size() < 2 || !json[0].is_string() || !json[1].is_array()) return false;
    std::vector<std::string> seen { Lower(Trim(text)) };
    for (const auto& entry : json[1]) {
        if (searches.size() >= limit) break;
        if (!entry.is_string()) continue;
        const auto& whole = entry.get_ref<const std::string&>();
        auto search = Trim(DisplayText(whole, kMaxSuggestText));
        // What Return would not search for is no search.
        if (search.empty() || whole.size() > kMaxSuggestText || !ResolveAddress(search).search) continue;
        auto lower = Lower(search);
        if (std::find(seen.begin(), seen.end(), lower) != seen.end()) continue;
        seen.push_back(std::move(lower));
        searches.push_back(std::move(search));
    }
    return true;
}

SearchSuggestions::Step SearchSuggestions::Typed(std::string_view typed, const SearchEngine& engine, int64_t now,
    const std::function<bool(std::string_view)>& keyword)
{
    fRequest = 0;
    const auto source = engine.id + '\n' + engine.suggestTemplate;
    if (source != fEngine) {
        Clear();
        fFailures = 0;
        fQuietUntil = INT64_MIN / 2;
        fEngine = source;
    }
    fText = SuggestText(typed, keyword);
    fURL = fText.empty() ? std::string() : SuggestURL(engine, fText);
    if (fURL.empty()) return {};
    std::erase_if(fKnown, [&](const Known& known) { return now - known.time > kKnownTime; });
    for (auto known = fKnown.begin(); known != fKnown.end(); ++known)
        if (known->text == fText) {
            fKnown.splice(fKnown.begin(), fKnown, known);
            return { known->searches };
        }
    if (now + kSuggestPause < fQuietUntil) return {};
    fRequest = ++fLast;
    return { {}, fRequest, std::max(kSuggestPause, fSent + kSuggestGap - now) };
}

std::string SearchSuggestions::Due(uint64_t request, int64_t now)
{
    if (!Wanted(request) || now < fQuietUntil) return {};
    fSent = now;
    return fURL;
}

bool SearchSuggestions::Answered(uint64_t request, int status, std::string_view body, int64_t retryAfter, int64_t now,
    std::vector<std::string>& searches)
{
    searches.clear();
    // Given up: only a refusal still counts, as it is about the next ones.
    if (!Wanted(request)) {
        if (request && request <= fLast && status == 429) Failed(true, retryAfter, now);
        return false;
    }
    fRequest = 0;
    // 204: the engine has none for this text.
    if (status != 204 && (status != 200 || !ReadSuggestions(fText, body, kMaxSearchSuggestions, searches))) {
        Failed(status == 429, retryAfter, now);
        return false;
    }
    fFailures = 0;
    fKnown.push_front({ fText, searches, now });
    if (fKnown.size() > kMaxKnown) fKnown.pop_back();
    return !searches.empty();
}

void SearchSuggestions::Failed(bool refused, int64_t retryAfter, int64_t now)
{
    const int times = fFailures = std::min(fFailures + 1, 20);
    int64_t quiet = 0;
    if (refused) quiet = kFirstRefusal << std::min(times - 1, 10);
    else if (times > kFailuresAllowed) quiet = kFirstFailure << std::min(times - kFailuresAllowed - 1, 10);
    if (refused && retryAfter > 0) quiet = std::max(quiet, std::min(retryAfter, kLongestQuiet / 1000) * 1000);
    fQuietUntil = std::max(fQuietUntil, now + std::min(quiet, kLongestQuiet));
}

void SearchSuggestions::Clear()
{
    fRequest = 0;
    fKnown.clear();
    fText.clear();
    fURL.clear();
}

void AddSearchSuggestions(AddressMatches& matches, const std::vector<std::string>& searches, const SearchEngine& engine, size_t limit)
{
    size_t added = 0;
    for (const auto& search : searches) {
        if (added == limit) break;
        auto url = engine.URL(search);
        if (std::any_of(matches.pages.begin(), matches.pages.end(), [&](const auto& row) { return row.url == url; })) continue;
        Suggestion row;
        row.url = std::move(url);
        row.title = search;
        row.kind = Suggestion::Kind::Search;
        row.label = "Search " + engine.name;
        matches.pages.push_back(std::move(row));
        ++added;
    }
}
}
