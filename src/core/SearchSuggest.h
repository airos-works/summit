#pragma once
// Suggestions from the chosen search engine in the address field (#825).
// Off by default (Profile::searchSuggestions), as what is typed goes to the
// engine. This decides when to ask, what for, and what an answer means; the
// platform asks, through OwnRequest. docs/browser-ui.md, "Suggestions
// from the search engine".
#include "Address.h"
#include "Suggest.h"
#include <cstdint>
#include <functional>
#include <list>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
inline constexpr size_t kMaxSuggestText = 200;
// An answer larger than this is not read.
inline constexpr size_t kMaxSuggestAnswer = 128 * 1024;
inline constexpr size_t kMaxSearchSuggestions = 4;
// How long after the last key it asks, and the least time between two
// requests (milliseconds).
inline constexpr int64_t kSuggestPause = 200;
inline constexpr int64_t kSuggestGap = 500;

// What of the typed text may go to the engine; empty for nothing: an
// address or something that may become one, a path, a "!bang", another
// engine's or a bookmark's keyword, and what looks like a password, a key or
// a number of a card, a phone or an account. keyword: whether a word is a
// bookmark's keyword or starts a name of the local network (StartsLocalName).
std::string SuggestText(std::string_view typed, const std::function<bool(std::string_view)>& keyword = {});

// Whether a page of the history or a bookmark is on a server whose name has
// no dot, or ends as those of a home network do, and starts with the word.
bool StartsLocalName(const std::vector<PageRecord>& pages, std::string_view word);

// The line under the switch: that the text goes to the engine, by name, or
// that the engine has no suggestions.
std::string SearchSuggestionsNote(const SearchEngine&);

// Where to ask; empty when the engine has no https address for it.
std::string SuggestURL(const SearchEngine&, std::string_view text);

// The searches in an answer (OpenSearch: ["text", ["one", "two"]]), without
// the text itself. False when it is not such an answer.
bool ReadSuggestions(std::string_view text, std::string_view answer, size_t limit, std::vector<std::string>& searches);

// One for each window. Times are milliseconds of any steady clock. In
// private and Tor windows and with the setting off, do not call Typed.
class SearchSuggestions {
public:
    struct Step {
        // Known already for this text.
        std::vector<std::string> searches;
        // To ask in `wait` milliseconds, if Due says so then; 0 for nothing.
        uint64_t request = 0;
        int64_t wait = 0;
    };
    // The text in the field changed. An older request is given up.
    Step Typed(std::string_view typed, const SearchEngine&, int64_t now, const std::function<bool(std::string_view)>& keyword = {});
    // The address to ask now; empty when newer text has come.
    std::string Due(uint64_t request, int64_t now);
    // Whether the answer is still wanted.
    bool Wanted(uint64_t request) const { return request && request == fRequest; }
    // An answer, or status 0 for a request that failed. retryAfter: the
    // header's seconds, 0 for none. True with new searches for the text in
    // the field.
    bool Answered(uint64_t request, int status, std::string_view body, int64_t retryAfter, int64_t now, std::vector<std::string>& searches);
    // The field was left, or an address opened.
    void Stop() { fRequest = 0; }
    // History was cleared, or the setting turned off.
    void Clear();

private:
    struct Known {
        std::string text;
        std::vector<std::string> searches;
        int64_t time;
    };
    void Failed(bool refused, int64_t retryAfter, int64_t now);

    std::string fEngine, fText, fURL;
    uint64_t fRequest = 0, fLast = 0;
    int64_t fSent = INT64_MIN / 2, fQuietUntil = INT64_MIN / 2;
    int fFailures = 0;
    std::list<Known> fKnown;
};

// Rows for them after the person's own matches; none that is there already.
void AddSearchSuggestions(AddressMatches&, const std::vector<std::string>& searches, const SearchEngine&, size_t limit = kMaxSearchSuggestions);
}
