// The Android app's address field besides pages: browser commands, the
// calculator and quick create (#631, #723; core/Commands.h), where typed sites
// lead (#722, core/AddressField.h), and searching a site and search engines of
// the person's own (#721, core/SiteSearch.h), and the search engine's
// suggestions (#825, core/SearchSuggest.h). Kotlin:
// works.airos.summit.browser.AddressNative.
#include "ContainerHistoryJni.h"
#include "core/Address.h"
#include "core/AddressField.h"
#include "core/Commands.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include "core/PageAddress.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

// ASCII only: NewStringUTF takes modified UTF-8.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

int64_t Milliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Main thread only, as the calls below. Never a private tab's.
summit::TypedRedirectWatch gTyped;
// The one address field there is.
summit::SiteSearchMode gSiteSearch;

// With gLock held: a bookmark's keyword keeps its word.
bool BookmarkKeyword(std::string_view word)
{
    return gProfile.bookmarks.ResolveKeyword(std::string(word) + " x").has_value();
}

} // namespace

#define ADDRESS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_AddressNative_##name

ADDRESS_JNI(void, commandPicked)(JNIEnv* env, jclass, jstring typed, jstring id)
{
    std::lock_guard lock(gLock);
    summit::commands::RecordPick(gProfile.commandPicks, ToString(env, typed), ToString(env, id), std::time(nullptr));
}

// ---- Where typed sites lead (#722). Each answers whether the profile changed. ----

ADDRESS_JNI(void, typed)(JNIEnv* env, jclass, jlong tab, jstring url) { gTyped.Typed(tab, ToString(env, url), Milliseconds()); }
// Ctrl+Enter (#824): www.word.com of one word, else "".
ADDRESS_JNI(jstring, wordAddress)(JNIEnv* env, jclass, jstring text) { return ToJava(env, json::array({ summit::WordAddress(ToString(env, text)) })); }
ADDRESS_JNI(void, forgetTyped)(JNIEnv*, jclass, jlong tab) { gTyped.Closed(tab); }

ADDRESS_JNI(jboolean, committed)(JNIEnv* env, jclass, jlong tab, jstring url, jstring title, jint container)
{
    const auto led = gTyped.Committed(tab, ToString(env, url), ToString(env, title), Milliseconds());
    std::lock_guard lock(gLock);
    return led && ChangeHistory(container, [&](auto& records) { return records.RememberTypedRedirect(*led, std::time(nullptr)); });
}

ADDRESS_JNI(jboolean, reloadLoads)(JNIEnv* env, jclass, jstring asked, jboolean noPage, jstring url)
{
    return !summit::AddressToLoad(ToString(env, asked), noPage, ToString(env, url)).empty();
}

ADDRESS_JNI(jboolean, titled)(JNIEnv* env, jclass, jlong tab, jstring url, jstring title, jint container)
{
    const auto led = gTyped.Titled(tab, ToString(env, url), ToString(env, title), Milliseconds());
    std::lock_guard lock(gLock);
    return led && ChangeHistory(container, [&](auto& records) { return records.RememberTypedRedirect(*led, std::time(nullptr)); });
}

// ---- Searching one site (#721) ----

// ["Search YouTube"], or [""].
ADDRESS_JNI(jstring, siteSearchHint)(JNIEnv* env, jclass, jstring text, jboolean privateTab)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json::array({ summit::SiteSearchMode().Hint(ToString(env, text), privateTab, BookmarkKeyword) }));
}

// ["Search YouTube", "youtube.com"], or [].
ADDRESS_JNI(jstring, siteSearchEnter)(JNIEnv* env, jclass, jstring text, jboolean privateTab)
{
    std::lock_guard lock(gLock);
    if (!gSiteSearch.Enter(ToString(env, text), privateTab, BookmarkKeyword))
        return ToJava(env, json::array());
    return ToJava(env, json::array({ gSiteSearch.Label(), gSiteSearch.Host() }));
}

ADDRESS_JNI(jstring, siteSearchURL)(JNIEnv* env, jclass, jstring text) { return ToJava(env, json::array({ gSiteSearch.URL(ToString(env, text)) })); }
ADDRESS_JNI(void, siteSearchLeave)(JNIEnv*, jclass) { gSiteSearch.Leave(); }

// ---- Suggestions from the search engine (#825) ----

namespace {

// The one address field there is; main thread only.
summit::SearchSuggestions gSuggestions;
summit::SearchEngine gSuggestEngine;
// The request that may go on; another number ends the one on its way.
std::atomic<uint64_t> gSuggestAsked { 0 };
struct SuggestAnswer {
    int status = 0;
    std::string body;
    int64_t retryAfter = 0;
};
std::mutex gSuggestAnswersLock;
std::map<uint64_t, SuggestAnswer> gSuggestAnswers;

json SuggestRows(const std::vector<std::string>& searches)
{
    summit::AddressMatches matches;
    summit::AddSearchSuggestions(matches, searches, gSuggestEngine);
    json rows = json::array();
    for (const auto& row : matches.pages)
        rows.push_back({ { "url", row.url }, { "title", row.title }, { "label", row.label } });
    return rows;
}

} // namespace

// The text in the field changed, in an ordinary tab: {"rows", "request", "wait": milliseconds until suggestDue}.
ADDRESS_JNI(jstring, suggestTyped)(JNIEnv* env, jclass, jstring text, jint container)
{
    gSuggestAsked = 0;
    std::lock_guard lock(gLock);
    summit::SearchSuggestions::Step step;
    if (!gProfile.searchSuggestions)
        gSuggestions.Clear();
    else if (summit::OwnConnectionAllowed("search-suggestions")) {
        gSuggestEngine = summit::SuggestionSearchEngine(false);
        step = gSuggestions.Typed(ToString(env, text), gSuggestEngine, Milliseconds(), [container](std::string_view word) {
            return gProfile.bookmarks.ResolveKeyword(word).has_value() || summit::StartsLocalName(HistoryFor(container).history, word)
                || summit::StartsLocalName(gProfile.bookmarks.Pages(), word);
        });
    }
    return ToJava(env, { { "rows", SuggestRows(step.searches) }, { "request", step.request }, { "wait", step.wait } });
}

// [the address to ask now], or [""].
ADDRESS_JNI(jstring, suggestDue)(JNIEnv* env, jclass, jlong request)
{
    const auto url = gSuggestions.Due(static_cast<uint64_t>(request), Milliseconds());
    if (!url.empty())
        gSuggestAsked = static_cast<uint64_t>(request);
    return ToJava(env, json::array({ url }));
}

// Sites never suggested (#1365).
ADDRESS_JNI(jstring, neverSuggested)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json(gProfile.neverSuggest));
}

// never: this address's site; else a host of the list may be suggested again.
ADDRESS_JNI(jboolean, neverSuggest)(JNIEnv* env, jclass, jstring site, jboolean never)
{
    std::lock_guard lock(gLock);
    return never ? gProfile.NeverSuggest(ToString(env, site)) : gProfile.neverSuggest.erase(ToString(env, site)) > 0;
}

// What a page's row can lose: [its site's name, "" when that cannot be left out; whether its history has it].
ADDRESS_JNI(jstring, suggestionOf)(JNIEnv* env, jclass, jstring address, jint container)
{
    std::lock_guard lock(gLock);
    const auto url = ToString(env, address);
    auto host = summit::AddressHost(url);
    if (host.starts_with("www.")) host.erase(0, 4);
    const auto& records = HistoryFor(container);
    const bool visited = std::any_of(records.history.begin(), records.history.end(), [&](const auto& page) { return page.url == url; })
        || std::any_of(records.typedRedirects.begin(), records.typedRedirects.end(), [&](const auto& redirect) { return redirect.Opens() == url || redirect.target == url; });
    return ToJava(env, json::array({ host, visited }));
}

// On a thread of its own. The answer is for suggestAnswered.
ADDRESS_JNI(void, suggestAsk)(JNIEnv* env, jclass, jlong number, jstring url)
{
    const auto id = static_cast<uint64_t>(number);
    SuggestAnswer answer;
    summit::network::OwnRequest request(ToString(env, url));
    if (auto* handle = request.Handle()) {
        request.TimeLimit(std::chrono::seconds(5));
        request.Body([](char* data, size_t size, size_t count, void* context) -> size_t {
            auto& body = static_cast<SuggestAnswer*>(context)->body;
            if (body.size() + size * count > summit::kMaxSuggestAnswer)
                return 0;
            body.append(data, size * count);
            return size * count;
        }, &answer);
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
            curl_slist_append(nullptr, "Accept: application/x-suggestions+json, application/json, text/javascript;q=0.9"), curl_slist_free_all);
        curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
        // Given up: newer text, the field left, or Summit in the background.
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, +[](void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
            return gSuggestAsked.load() == *static_cast<const uint64_t*>(context) ? 0 : 1;
        });
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &id);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        if (gSuggestAsked == id && request.Perform() == CURLE_OK) {
            answer.status = static_cast<int>(request.Status());
            curl_off_t retry = 0;
            if (curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &retry) == CURLE_OK)
                answer.retryAfter = std::clamp<curl_off_t>(retry, 0, 24 * 3600);
        }
    }
    std::lock_guard lock(gSuggestAnswersLock);
    gSuggestAnswers[id] = std::move(answer);
}

// Its rows, when they are still wanted.
ADDRESS_JNI(jstring, suggestAnswered)(JNIEnv* env, jclass, jlong number)
{
    const auto id = static_cast<uint64_t>(number);
    SuggestAnswer answer;
    {
        std::lock_guard lock(gSuggestAnswersLock);
        if (const auto found = gSuggestAnswers.extract(id))
            answer = std::move(found.mapped());
    }
    std::vector<std::string> searches;
    if (!gSuggestions.Answered(id, answer.status, answer.body, answer.retryAfter, Milliseconds(), searches))
        searches.clear();
    return ToJava(env, SuggestRows(searches));
}

// The field was left, a page opens, or Summit went to the background; forget: history was cleared, or they were turned off.
ADDRESS_JNI(void, suggestStop)(JNIEnv*, jclass, jboolean forget)
{
    gSuggestAsked = 0;
    if (forget)
        gSuggestions.Clear();
    else
        gSuggestions.Stop();
}

ADDRESS_JNI(jstring, suggestNote)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    auto note = summit::SearchSuggestionsNote(summit::SuggestionSearchEngine(false));
    // Android has tabs of these, no windows.
    if (const auto at = note.find("Tor windows"); at != std::string::npos)
        note.replace(at, 11, "Tor tabs");
    return ToJava(env, json::array({ note }));
}

// ---- Search engines of the person's own (#721) ----

namespace {

json EngineJson(const summit::CustomEngine& engine)
{
    return { { "id", engine.id }, { "name", engine.name }, { "keyword", engine.keyword }, { "address", engine.address }, { "suggestions", engine.suggestions } };
}

} // namespace

ADDRESS_JNI(jstring, engines)(JNIEnv* env, jclass)
{
    json list = json::array();
    std::lock_guard lock(gLock);
    for (const auto& [id, engine] : gProfile.customEngines)
        list.push_back(EngineJson(engine));
    return ToJava(env, list);
}

// What is wrong with it, [""] when it was saved.
ADDRESS_JNI(jstring, saveEngine)(JNIEnv* env, jclass, jstring text)
{
    const auto item = json::parse(ToString(env, text), nullptr, false);
    if (!item.is_object())
        return ToJava(env, json::array({ "" }));
    std::lock_guard lock(gLock);
    return ToJava(env, json::array({ gProfile.SaveCustomEngine({ item.value("id", ""), item.value("name", ""), item.value("keyword", ""),
        item.value("address", ""), item.value("suggestions", "") }) }));
}

ADDRESS_JNI(void, removeEngine)(JNIEnv* env, jclass, jstring id)
{
    std::lock_guard lock(gLock);
    gProfile.RemoveCustomEngine(ToString(env, id));
}

ADDRESS_JNI(jstring, openSearchScript)(JNIEnv* env, jclass) { return ToJava(env, json::array({ summit::kOpenSearchLinksScript })); }

// The addresses of a page's own engines.
ADDRESS_JNI(jstring, openSearchLinks)(JNIEnv* env, jclass, jstring answer, jstring page)
{
    json list = json::array();
    for (const auto& link : summit::ParseOpenSearchLinks(ToString(env, answer), ToString(env, page)))
        list.push_back(link.url);
    return ToJava(env, list);
}

// The engine a description document describes, or {}.
ADDRESS_JNI(jstring, openSearchEngine)(JNIEnv* env, jclass, jstring document)
{
    std::string error;
    const auto engine = summit::ParseOpenSearch(ToString(env, document), error);
    return ToJava(env, engine ? EngineJson(*engine) : json::object());
}
