#include "MainThread.h"
#include "Palette.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include <thread>

// Searches that the chosen search engine suggests, under the person's own
// matches (#825). What is asked, and when, is src/core/SearchSuggest.h.
namespace summit::win {
namespace {
constexpr UINT_PTR kAskTimer = 825;

struct Answer {
    int status = 0; // 0: none
    std::string body;
    int64_t retryAfter = 0;
};

int64_t milliseconds() { return int64_t(GetTickCount64()); }

Answer ask(const std::string& url)
{
    Answer answer;
    network::OwnRequest request(url);
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr, "Accept: application/x-suggestions+json, application/json, text/javascript;q=0.9"), curl_slist_free_all);
    auto* easy = request.Handle();
    if (!easy) return answer;
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    request.TimeLimit(std::chrono::seconds(5));
    request.Body(+[](char* data, size_t size, size_t count, void* context) -> size_t {
        auto& body = *static_cast<std::string*>(context);
        if (body.size() + size * count > kMaxSuggestAnswer) return 0;
        body.append(data, size * count);
        return size * count;
    }, &answer.body);
    if (request.Perform() != CURLE_OK) return {};
    answer.status = int(request.Status());
    curl_off_t wait = 0;
    if (curl_easy_getinfo(easy, CURLINFO_RETRY_AFTER, &wait) == CURLE_OK) answer.retryAfter = wait;
    return answer;
}
}

void Palette::suggestSearches(AddressMatches& matches)
{
    const auto& profile = window.app.profile;
    if (!profile.searchSuggestions) {
        forgetSearches();
        return;
    }
    if (window.unrecorded() || window.tor || site.Active() || !OwnConnectionAllowed("search-suggestions")) return;
    askedEngine = SuggestionSearchEngine(false, false);
    const auto step = searches.Typed(text, askedEngine, milliseconds(), [&profile](std::string_view word) {
        return profile.bookmarks.ResolveKeyword(word).has_value() || StartsLocalName(profile.history, word)
            || StartsLocalName(profile.bookmarks.Pages(), word);
    });
    if (!step.request) {
        AddSearchSuggestions(matches, step.searches, askedEngine);
        return;
    }
    ownMatches = matches.pages;
    question = step.request;
    SetTimer(list, kAskTimer, UINT(step.wait), nullptr);
}

void Palette::stopSearches()
{
    searches.Stop();
    if (std::exchange(question, 0)) KillTimer(list, kAskTimer);
}

void Palette::forgetSearches()
{
    stopSearches();
    searches.Clear();
}

bool Palette::askSearches(UINT_PTR timer)
{
    if (timer != kAskTimer) return false;
    KillTimer(list, kAskTimer);
    const auto url = searches.Due(question, milliseconds());
    if (url.empty()) return true;
    std::thread([url, request = question, self = std::weak_ptr(alive)] {
        onMain([self, request, answer = ask(url)] {
            if (const auto palette = self.lock()) (*palette)->searchesArrived(request, answer.status, answer.body, answer.retryAfter);
        });
    }).detach();
    return true;
}

// The new rows come at the end: the rows above, the chosen one and what
// Enter does stay as they are.
void Palette::searchesArrived(uint64_t request, int status, const std::string& body, int64_t retryAfter)
{
    std::vector<std::string> found;
    if (!searches.Answered(request, status, body, retryAfter, milliseconds(), found) || !visible()) return;
    AddressMatches matches { {}, std::move(ownMatches) };
    const auto own = matches.pages.size();
    AddSearchSuggestions(matches, found, askedEngine);
    const auto before = rows.size();
    for (size_t i = own; i < matches.pages.size(); ++i) rows.push_back(searchRow(matches.pages[i]));
    if (rows.size() == before) return;
    const auto top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    for (size_t i = before; i < rows.size(); ++i) addToList(rows[i]);
    SendMessageW(list, LB_SETTOPINDEX, WPARAM(top), 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    place();
}

PaletteRow Palette::searchRow(const Suggestion& item) const
{
    PaletteRow row;
    row.title = wide(DisplayText(item.title, 200));
    row.detail = wide(item.label);
    row.text = item.title;
    row.engine = askedEngine.id;
    return row;
}
}
