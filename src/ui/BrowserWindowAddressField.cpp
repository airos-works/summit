// What the address field remembers and offers besides pages (#722,
// core/AddressField.h), and searching one site from it (#721,
// core/SiteSearch.h). docs/browser-ui.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "AddressSuggestions.h"
#include "Chrome.h"
#include "FaviconCache.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "SearchEnginePreferences.h"
#include "SharedProfile.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include <MessageRunner.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <memory>
#include <thread>
#include <utility>

namespace summit {
namespace {
constexpr uint64 kSearchLinksQuery = 0x6f73656172636873ULL;
std::string WithoutScheme(const std::string& url)
{
    const auto at = url.find("://");
    std::string address = at == std::string::npos ? url : url.substr(at + 3);
    if (address.ends_with('/')) address.pop_back();
    return address;
}
int64_t Now() { return system_time() / 1000; }

size_t ReceiveSuggestions(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<std::string*>(context);
    if (body.size() + size * count > kMaxSuggestAnswer) return 0;
    body.append(data, size * count);
    return size * count;
}

// No cookies and no redirects: only the engine's own address learns the text.
void GetSuggestions(const std::string& url, BMessage& answer)
{
    std::string body;
    network::OwnRequest get(url);
    auto* handle = get.Handle();
    if (!handle) return;
    get.TimeLimit(std::chrono::seconds(5));
    get.Body(ReceiveSuggestions, &body);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr,
        "Accept: application/x-suggestions+json, application/json, text/javascript;q=0.9"), curl_slist_free_all);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
    if (get.Perform() != CURLE_OK) return;
    curl_off_t retry = 0;
    if (curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &retry) != CURLE_OK) retry = 0;
    answer.AddInt32("status", int32(get.Status()));
    answer.AddInt32("retry", int32(std::clamp<curl_off_t>(retry, 0, 24 * 3600)));
    answer.AddData("body", B_RAW_TYPE, body.data(), body.size());
}
}

void BrowserWindow::SearchSuggestionsFor(const std::string& typed, const SearchEngine& engine, AddressMatches matches)
{
    const auto* tab = ActiveTab();
    SearchSuggestions::Step step;
    fShared->ReadFor(HistoryContainer(), [&](const Profile& profile, const Profile& records) {
        if (!profile.searchSuggestions) {
            fSearchSuggestions.Clear();
            return;
        }
        if (fPrivate || fTor || !tab || Unrecorded(*tab) || !OwnConnectionAllowed("search-suggestions")) return;
        const auto pages = profile.bookmarks.Pages();
        step = fSearchSuggestions.Typed(typed, engine, Now(), [&](std::string_view word) {
            return profile.bookmarks.ResolveKeyword(word).has_value() || StartsLocalName(records.history, word) || StartsLocalName(pages, word);
        });
    });
    fSuggestEngine = engine;
    fOwnMatches = std::move(matches);
    if (!step.request) {
        ShowSearchSuggestions(step.searches);
        return;
    }
    BMessage ask(kAskSearchSuggestions);
    ask.AddUInt64("request", step.request);
    BMessageRunner::StartSending(BMessenger(this), &ask, std::max<int64_t>(step.wait, 1) * 1000, 1);
}

void BrowserWindow::AskSearchSuggestions(uint64 request)
{
    const std::string url = fSearchSuggestions.Due(request, Now());
    if (url.empty()) return;
    std::thread([url, request, window = BMessenger(this)] {
        BMessage answer(kSearchSuggestionsAnswer);
        answer.AddUInt64("request", request);
        GetSuggestions(url, answer);
        window.SendMessage(&answer);
    }).detach();
}

void BrowserWindow::SearchSuggestionsCame(const BMessage& answer)
{
    const void* data = nullptr;
    ssize_t size = 0;
    if (answer.FindData("body", B_RAW_TYPE, &data, &size) != B_OK) size = 0;
    std::vector<std::string> searches;
    if (fSearchSuggestions.Answered(answer.GetUInt64("request", 0), answer.GetInt32("status", 0),
            std::string_view(static_cast<const char*>(data), size_t(size)), answer.GetInt32("retry", 0), Now(), searches))
        ShowSearchSuggestions(searches);
}

void BrowserWindow::ShowSearchSuggestions(const std::vector<std::string>& searches)
{
    if (searches.empty() || !fSuggestions->IsShowing() || !fAddress->TextView()->IsFocus()) return;
    auto matches = fOwnMatches;
    AddSearchSuggestions(matches, searches, fSuggestEngine);
    std::vector<SuggestionRow> rows;
    for (size_t i = fOwnMatches.pages.size(); i < matches.pages.size(); ++i) {
        SuggestionRow row;
        row.kind = SuggestionRow::Kind::Search;
        row.title = row.fill = matches.pages[i].title;
        row.detail = "Search with " + fSuggestEngine.name;
        row.url = matches.pages[i].url;
        rows.push_back(std::move(row));
    }
    fSuggestions->InsertSearches(fAddress->ConvertToScreen(fAddress->Bounds()), std::move(rows), fLateSearchPlace);
}

void BrowserWindow::ShowPageAddress(const std::string& url)
{
    const std::string shown = DisplayURL(url), before = std::exchange(fAddressOfPage, shown);
    auto* textView = fAddress->TextView();
    if (!textView->IsFocus()) {
        fAddress->SetText(shown.c_str());
        return;
    }
    if (fSiteSearch.Active() || !fOmniboxExtension.empty()) return;
    const std::string text = fAddress->Text();
    if (text == shown || text != before) return;
    int32 start = 0, end = 0;
    textView->GetSelection(&start, &end);
    const bool all = start == 0 && end == int32(text.size());
    HideSuggestions();
    fAutofill = {};
    fAddressTyped = fAddressShown = shown;
    fAddress->SetText(shown.c_str());
    if (all) textView->SelectAll();
    else textView->Select(std::min(start, int32(shown.size())), std::min(end, int32(shown.size())));
    fAddressUndo.Changed(shown);
}

// An address the user typed or completed (or, typed false, any other
// navigation the browser starts): where it leads is remembered.
void BrowserWindow::WatchTypedAddress(Tab& tab, const std::string& url, bool typed)
{
    tab.byForgetting.Starts(true);
    fTypedWatch.Closed(tab.id);
    if (!typed || Unrecorded(tab)) return;
    fTypedWatch.Typed(tab.id, url, Now());
    fTypedLoad = {tab.id, 0, WithoutScheme(url)};
}

void BrowserWindow::TypedLoadStarted(const Tab& tab, const std::string& url)
{
    // The second load after the typed one is a link's or the page's own,
    // unless it is the same address again: https did not answer, now http.
    if (fTypedLoad.tab == tab.id && ++fTypedLoad.loads > 1 && WithoutScheme(url) != fTypedLoad.address) fTypedWatch.Closed(tab.id);
}

void BrowserWindow::TypedAddressLanded(const Tab& tab, const std::string& url, const std::string& title, bool retitled)
{
    if (Unrecorded(tab) || tab.byForgetting.Quiet()) return;
    auto redirect = retitled ? fTypedWatch.Titled(tab.id, url, title, Now()) : fTypedWatch.Committed(tab.id, url, title, Now());
    if (!redirect) return;
    fShared->ChangeHistory(tab.container, [&](Profile& records) {
        return records.RememberTypedRedirect(std::move(*redirect), std::time(nullptr));
    }, BMessenger(this));
}

// Site search. The hint for the first row's end: what Tab does.
std::string BrowserWindow::SiteSearchHint(const std::string& text) const
{
    const auto* tab = const_cast<BrowserWindow*>(this)->ActiveTab();
    const auto hint = fSiteSearch.Hint(text, tab && Unrecorded(*tab), BookmarkKeywordOwns());
    return hint.empty() ? hint : "Tab: " + hint;
}

bool BrowserWindow::EnterSiteSearch()
{
    const auto* tab = ActiveTab();
    if (!tab || !fSiteSearch.Enter(fAddress->Text(), Unrecorded(*tab), BookmarkKeywordOwns())) return false;
    EndOmnibox(true);
    HideSuggestions();
    ShowSiteSearchChip();
    fAutofill = {};
    fAddressTyped.clear();
    fAddressShown.clear();
    fAddress->SetText("");
    ShowSiteSuggestions("");
    return true;
}

// back: the text that was there returns, as if it had just been typed.
void BrowserWindow::LeaveSiteSearch(bool back)
{
    if (!fSiteSearch.Active()) return;
    const std::string typed = fSiteSearch.Typed();
    fSiteSearch.Leave();
    ShowSiteSearchChip();
    if (!back) return;
    HideSuggestions();
    fAutofill = {};
    fAddressTyped = fAddressShown = typed;
    fAddress->SetText(typed.c_str());
    fAddress->TextView()->Select(typed.size(), typed.size());
    if (fAddress->TextView()->IsFocus()) ShowSuggestions(typed);
}

void BrowserWindow::ShowSiteSuggestions(const std::string& typed)
{
    std::vector<SuggestionRow> rows;
    SuggestionRow first;
    const auto terms = Trim(typed);
    first.kind = terms.empty() ? SuggestionRow::Kind::Site : SuggestionRow::Kind::Search;
    first.title = terms.empty() ? fSiteSearch.Host() : terms;
    first.detail = terms.empty() ? "Visit" : fSiteSearch.Label();
    first.url = fSiteSearch.URL(typed);
    first.fill = typed;
    rows.push_back(std::move(first));
    const auto pages = fShared->ReadFor(HistoryContainer(), [&](const Profile& profile, const Profile& records) {
        const std::vector<PageRecord> empty;
        return SuggestPages(fPrivate || fTor ? empty : records.history, profile.bookmarks.Pages(), fSiteSearch.Host() + " " + typed, std::time(nullptr), 7);
    });
    for (const auto& page : pages) {
        SuggestionRow row;
        row.kind = page.kind == Suggestion::Kind::Bookmark ? SuggestionRow::Kind::Bookmark : SuggestionRow::Kind::History;
        row.title = page.title.empty() ? ShortAddress(page.url) : page.title;
        row.detail = ShortAddress(page.url);
        row.url = page.url;
        row.fill = DisplayURL(page.url);
        row.icon = fFavicons->Icon(page.url);
        rows.push_back(std::move(row));
    }
    fSuggestions->Show(fAddress->ConvertToScreen(fAddress->Bounds()), std::move(rows));
}

// Edit › Add Search Engine…: what the page offers (OpenSearch), or an empty
// form. Nothing is fetched before it is asked for, nor for private pages.
void BrowserWindow::AddSearchEngine()
{
    auto* tab = ActiveTab();
    if (!tab || !tab->view || Unrecorded(*tab) || (tab->url.rfind("https://", 0) != 0 && tab->url.rfind("http://", 0) != 0)) {
        EditSearchEngine(fShared, BMessenger(this), {});
        return;
    }
    fSearchLinksURL = tab->url;
    tab->view->EvaluateJavaScriptIsolated(kOpenSearchLinksScript, BMessenger(this), kSearchLinksQuery, tab->loadGeneration);
}

bool BrowserWindow::SearchLinksResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kSearchLinksQuery) return false;
    auto* tab = ActiveTab();
    const auto links = ParseOpenSearchLinks(message.GetString("result", ""), fSearchLinksURL);
    if (links.empty() || !tab || tab->url != fSearchLinksURL) {
        EditSearchEngine(fShared, BMessenger(this), {}, links.empty() ? "This page offers no search engine. You can fill in one yourself." : "");
        return true;
    }
    fStatus->SetText("Reading the page's search engine…");
    // With the cookies the page's own session has for the address.
    FetchSearchEngine(fShared, BMessenger(this), links.front(), tab->view);
    return true;
}
}
#endif
