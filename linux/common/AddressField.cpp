// Summit for Linux: what the address field offers and remembers (#722,
// core/AddressField.h), searching one site from it, and a page's own search
// engine (#721, core/SiteSearch.h). Shared by GNOME and KDE.
#include "common/Browser.h"
#include "common/SiteRequest.h"
#include "WorldScripts.h"

#include "core/AddressField.h"
#include "core/OwnConnections.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"

#include <algorithm>
#include <ctime>

namespace summit::desktop {
namespace {

int64_t Milliseconds() { return g_get_monotonic_time() / 1000; }

// Null when it has closed meanwhile.
Window* FindWindow(uint64_t id)
{
    for (auto& window : Browser::shared().windows())
        if (window->id() == id)
            return window.get();
    return nullptr;
}

} // namespace

summit::AddressMatches Window::addressMatches(const std::string& text, bool complete) const
{
    constexpr size_t kRows = 8;
    const auto& profile = fBrowser->fProfile;
    const auto& records = fBrowser->historyOf(fSelected);
    const auto now = std::time(nullptr);
    if (fSiteSearch.Active())
        return { {}, summit::SuggestPages(records.history, profile.bookmarks.Pages(), fSiteSearch.Host() + " " + text, now, kRows) };
    auto matches = summit::MatchAddress(records.history, profile.bookmarks.Pages(), text, now, kRows, complete);
    const auto typed = summit::Trim(text);
    if (!fPrivate && !fTor && !(fSelected && fSelected->offTheRecord()))
        summit::AddTypedRedirects(matches, records.typedRedirects, text, kRows, complete);
    if (profile.bookmarks.ResolveKeyword(typed))
        return matches;
    summit::AddEmailSite(matches, typed, kRows);
    auto tabs = suggestibleTabs();
    std::stable_sort(tabs.begin(), tabs.end(), [this](const auto& a, const auto& b) {
        const auto* first = find(static_cast<uint64_t>(a.id));
        const auto* second = find(static_cast<uint64_t>(b.id));
        // (A pin without a tab comes after them.)
        return first && (!second || first->fSelectionOrder > second->fSelectionOrder);
    });
    summit::AddOpenTabs(matches, tabs, typed, kRows);
    if (profile.openTabFirst)
        summit::PreferOpenTab(matches, tabs, typed, kRows);
    return matches;
}

void Window::askSearchSuggestions(const std::string& typed, summit::AddressMatches& matches)
{
    stopSearchSuggestions();
    const auto& profile = fBrowser->fProfile;
    if (!profile.searchSuggestions) {
        fSearchSuggestions.Clear();
        return;
    }
    if (fPrivate || fTor || fSiteSearch.Active() || (fSelected && fSelected->unrecorded()) || !summit::OwnConnectionAllowed("search-suggestions"))
        return;
    const auto engine = searchEngine();
    const auto step = fSearchSuggestions.Typed(typed, engine, Milliseconds(), [&profile, &records = fBrowser->historyOf(fSelected)](std::string_view word) {
        return profile.bookmarks.ResolveKeyword(word).has_value() || summit::StartsLocalName(records.history, word)
            || summit::StartsLocalName(profile.bookmarks.Pages(), word);
    });
    if (!step.request) {
        summit::AddSearchSuggestions(matches, step.searches, engine);
        return;
    }
    fOwnMatches = matches.pages;
    struct Question {
        uint64_t window, request;
        summit::SearchEngine engine;
    };
    fSuggestSource = g_timeout_add_full(G_PRIORITY_DEFAULT, static_cast<guint>(step.wait), +[](gpointer data) -> gboolean {
        const auto question = *static_cast<Question*>(data);
        auto* window = FindWindow(question.window);
        if (!window)
            return G_SOURCE_REMOVE;
        window->fSuggestSource = 0;
        SiteQuestion get;
        get.url = window->fSearchSuggestions.Due(question.request, Milliseconds());
        if (get.url.empty())
            return G_SOURCE_REMOVE;
        get.accept = "application/x-suggestions+json, application/json, text/javascript;q=0.9";
        get.most = summit::kMaxSuggestAnswer;
        get.seconds = 5;
        AskSite(get, [question](SiteAnswer answer) {
            auto* window = FindWindow(question.window);
            std::vector<std::string> searches;
            if (!window || !window->fSearchSuggestions.Answered(question.request, answer.status, answer.body, answer.retryAfter, Milliseconds(), searches))
                return;
            summit::AddressMatches matches { {}, std::move(window->fOwnMatches) };
            const auto own = matches.pages.size();
            summit::AddSearchSuggestions(matches, searches, question.engine);
            matches.pages.erase(matches.pages.begin(), matches.pages.begin() + static_cast<std::ptrdiff_t>(own));
            if (window->fDelegate && !matches.pages.empty())
                window->fDelegate->searchSuggestionsArrived(matches.pages);
        });
        return G_SOURCE_REMOVE;
    }, new Question { id(), step.request, engine }, +[](gpointer data) { delete static_cast<Question*>(data); });
}

void Window::stopSearchSuggestions()
{
    fSearchSuggestions.Stop();
    if (fSuggestSource)
        g_source_remove(std::exchange(fSuggestSource, 0));
}

void Window::goTyped(const std::string& text)
{
    const auto typed = summit::Trim(text);
    const bool keyword = fBrowser->fProfile.bookmarks.ResolveKeyword(typed).has_value();
    go(typed);
    if (!fSelected || keyword || fPrivate || fTor || fSelected->unrecorded())
        return;
    const auto address = resolve(typed);
    if (!address.search && address.bang.empty() && address.error.empty())
        fBrowser->fTypedRedirects.Typed(static_cast<int64_t>(fSelected->id()), address.url, Milliseconds());
}

void Browser::typedCommitted(Tab& tab)
{
    const std::string url = tab.showsPage() ? tab.fUrl : std::string();
    // A warning in the page's place is not where the address led.
    if (tab.unrecorded() || url.empty() || (!tab.fSafetyToken.empty() && tab.fSafetyURL == url)) {
        fTypedRedirects.Closed(static_cast<int64_t>(tab.id()));
        return;
    }
    if (auto led = fTypedRedirects.Committed(static_cast<int64_t>(tab.id()), url, {}, Milliseconds()))
        changeHistory(tab, [&](summit::Profile& records) { return records.RememberTypedRedirect(std::move(*led), std::time(nullptr)); });
}

void Browser::typedTitled(Tab& tab)
{
    if (tab.unrecorded())
        return;
    if (auto led = fTypedRedirects.Titled(static_cast<int64_t>(tab.id()), tab.fUrl, tab.fTitle, Milliseconds()))
        changeHistory(tab, [&](summit::Profile& records) { return records.RememberTypedRedirect(std::move(*led), std::time(nullptr)); });
}

// ---------------------------------------------------------------- one site

std::string Window::siteSearchHint(const std::string& text) const
{
    if (fSiteSearch.Active() || !fWebApp.empty())
        return {};
    return fSiteSearch.Hint(text, fPrivate || fTor || (fSelected && fSelected->offTheRecord()),
        [this](std::string_view word) { return fBrowser->fProfile.bookmarks.ResolveKeyword(word).has_value(); });
}

bool Window::enterSiteSearch(const std::string& text)
{
    if (!fWebApp.empty())
        return false;
    return fSiteSearch.Enter(text, fPrivate || fTor || (fSelected && fSelected->offTheRecord()),
        [this](std::string_view word) { return fBrowser->fProfile.bookmarks.ResolveKeyword(word).has_value(); });
}

void Window::goSiteSearch(const std::string& text)
{
    const auto url = fSiteSearch.URL(text);
    fSiteSearch.Leave();
    if (url.empty())
        return;
    if (!fSelected)
        newTab(url);
    else
        goResolved(url);
}

// ---------------------------------------------------------------- a page's engine

bool Browser::canAddSearchEngine(const Tab* tab) const
{
    return tab && tab->view() && !tab->fPrivate && !tab->isTor() && !tab->offTheRecord()
        && (tab->url().starts_with("https://") || tab->url().starts_with("http://"));
}

void Browser::findSearchEngines(Tab& tab, std::function<void(std::vector<summit::OpenSearchLink>)> done)
{
    if (!canAddSearchEngine(&tab)) {
        done({});
        return;
    }
    struct Question {
        std::string page;
        std::function<void(std::vector<summit::OpenSearchLink>)> done;
    };
    webkit_web_view_evaluate_javascript(tab.fView, summit::kOpenSearchLinksScript, -1, HeldWorld("summit-search"), nullptr, nullptr,
        [](GObject* view, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Question> question(static_cast<Question*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(view), result, nullptr);
            g_autofree char* json = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            question->done(json ? summit::ParseOpenSearchLinks(json, question->page) : std::vector<summit::OpenSearchLink>());
        }, new Question { tab.url(), std::move(done) });
}

void Browser::readSearchEngine(Tab& tab, const summit::OpenSearchLink& link, std::function<void(std::optional<summit::CustomEngine>, std::string)> done)
{
    SiteQuestion question;
    question.url = link.url;
    question.accept = "application/opensearchdescription+xml, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5";
    // The page's own site has its cookies; another site is asked without.
    if (summit::AddressHost(link.url) == summit::AddressHost(tab.url()))
        question.cookies = session(tab);
    if (tab.fView)
        if (const char* agent = webkit_settings_get_user_agent(webkit_web_view_get_settings(tab.fView)))
            question.userAgent = agent;
    question.most = summit::kMaxOpenSearchBytes;
    AskSite(question, [done = std::move(done)](SiteAnswer answer) {
        if (answer.status != 200) {
            done(std::nullopt, "The page's search engine could not be read.");
            return;
        }
        std::string error;
        auto engine = summit::ParseOpenSearch(answer.body, error);
        done(std::move(engine), std::move(error));
    });
}

} // namespace summit::desktop
