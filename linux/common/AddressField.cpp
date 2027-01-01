// Summit for Linux: what the address field offers and remembers (#722,
// core/AddressField.h), searching one site from it, and a page's own search
// engine (#721, core/SiteSearch.h). Shared by GNOME and KDE.
#include "common/Browser.h"
#include "common/Pages.h"
#include "common/AddressList.h"
#include "core/Bangs.h"
#include "core/Commands.h"
#include "common/SiteRequest.h"
#include "WorldScripts.h"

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
    const bool recorded = !fPrivate && !fTor && !(fSelected && fSelected->offTheRecord());
    const std::vector<PageRecord> empty;
    const auto& history = recorded ? records.history : empty;
    if (fSiteSearch.Active())
        return { {}, summit::SuggestPages(history, profile.bookmarks.Pages(), fSiteSearch.Host() + " " + text, now, kRows) };
    auto matches = summit::MatchAddress(history, profile.bookmarks.Pages(), text, now, kRows, complete, profile.neverSuggest);
    const auto typed = summit::Trim(text);
    if (recorded)
        summit::AddTypedRedirects(matches, records.typedRedirects, text, kRows, complete, profile.neverSuggest);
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
    // Spaces and folders of pins by name (#1354); never in a private window.
    if (recorded && spacesOn())
        summit::AddPlaces(matches, profile, typed, kRows, activeSpace().id);
    return matches;
}

AddressList MakeAddressList(Window& window, const Profile& profile, const std::string& text, AddressMatches matches,
    const std::function<bool(std::string_view)>& supported, const std::function<std::string(std::string_view)>& shortcut)
{
    using What = AddressRow::What;
    using Kind = Suggestion::Kind;
    AddressList result;
    const auto typed = Trim(text);
    auto add = [&](std::string title, std::string detail, std::string target,
                   const char* gnome = "system-search-symbolic", const char* kde = "edit-find") -> AddressChoice& {
        return result.choices.emplace_back(std::move(title), std::move(detail), std::move(target), gnome, kde);
    };
    std::vector<AddressRow> rows;
    if (window.siteSearch().Active()) {
        // In site mode only the search of that site and its pages are offered.
        add(typed, window.siteSearch().Label(), window.siteSearch().URL(typed));
        for (auto& page : matches.pages)
            rows.push_back({ What::Page, std::move(page) });
    } else {
        AddressListParts parts;
        parts.typed = typed;
        parts.provider = window.searchEngine();
        if (auto keyword = profile.bookmarks.ResolveKeyword(typed)) {
            parts.keyword = Suggestion { keyword->url, keyword->title, Kind::Bookmark };
            matches.fill = {};
        } else {
            parts.address = window.resolve(typed);
            if (!typed.starts_with("!"))
                parts.commands = window.commandRows(typed, supported, shortcut);
            for (const auto& bang : bangs::Suggest(typed, 8))
                if (bang.fill != typed)
                    parts.bangs.push_back({ bang.fill, "!" + bang.trigger, Kind::Search, 0, 0, bang.name + " · " + bang.host });
            parts.engines = window.searchChoices(typed);
        }
        result.completion = matches.fill.text;
        parts.siteSearch = window.siteSearchHint(result.completion.empty() ? typed : result.completion);
        parts.matches = std::move(matches);
        rows = AddressRows(std::move(parts));
        result.lateSearchPlace = LateSearchPlace(rows, -1);
    }
    for (const auto& row : rows) {
        const auto& item = row.item;
        switch (row.what) {
        case What::Go:
        case What::Keyword:
            add("Go to " + ShortAddress(item.url), item.title, row.what == What::Keyword ? typed : item.url,
                "go-next-symbolic", "go-next");
            break;
        case What::Search:
            add(item.title, "Search " + row.engine.name, row.engine.URL(item.title));
            break;
        case What::Bang:
            add(item.title, "Bang · " + ShortAddress(item.url), typed);
            break;
        case What::BangHint:
        case What::Suggested:
            add(item.title, item.label, item.url);
            break;
        case What::Page:
            if (item.kind == Kind::Space)
                add(item.title, "Go to this space", typed, "view-grid-symbolic", "view-grid").command = "place:space:" + item.command;
            else if (item.kind == Kind::PinFolder)
                add(item.title, item.label.empty() ? "Show this pin folder" : "Show this pin folder · " + item.label, typed, "folder-symbolic", "folder").command
                    = "place:folder:" + item.command;
            else if (item.tabID)
                add("Switch to " + item.label + " · " + item.title, ShortAddress(item.url), item.url, "tab-new-symbolic", "tab-new").tabID = item.tabID;
            else {
                const auto address = ShortAddress(item.url);
                add(item.title.empty() ? address : item.title, item.title.empty() ? "" : address, item.url,
                    item.kind == Kind::Bookmark ? "starred-symbolic" : item.kind == Kind::Site ? "web-browser-symbolic" : "document-open-recent-symbolic",
                    item.kind == Kind::Bookmark ? "bookmarks" : item.kind == Kind::Site ? "internet-web-browser" : "view-history");
                result.choices.back().recorded = item.kind == Kind::History;
                if (const bool kept = !window.isPrivate() && !(window.selected() && window.selected()->offTheRecord());
                    kept && (item.url.starts_with("http://") || item.url.starts_with("https://"))) {
                    auto host = AddressHost(item.url);
                    result.choices.back().host = host.starts_with("www.") ? host.substr(4) : host;
                }
            }
            break;
        case What::Command:
            if (item.kind == Kind::Calculator)
                add(item.title, "Enter copies " + item.url, typed, "accessories-calculator-symbolic", "accessories-calculator").calculation = item.url;
            else if (item.kind == Kind::QuickCreate)
                add(item.title, ShortAddress(item.url), item.url, "document-new-symbolic", "document-new");
            else {
                const auto* command = commands::Find(item.command);
                bool settings = command && commands::OpensPreferences(*command);
                add(item.title, settings ? "Preferences" : item.label, typed,
                    settings ? "preferences-system-symbolic" : "system-run-symbolic", settings ? "configure" : "system-run").command = item.command;
            }
            break;
        case What::SiteSearch: {
            const auto& whole = result.completion.empty() ? typed : result.completion;
            add(item.title, "Tab", whole).site = whole;
            break;
        }
        case What::Engine:
            add("Search with " + row.engine.name, typed, typed).engine = row.engine.id;
            break;
        }
        // Normal navigation still goes through goTyped, including typed
        // redirects, HTTPS upgrades and Tor. Only these rows override it.
        auto& choice = result.choices.back();
        choice.enter = row.enter && (choice.tabID || !choice.command.empty() || !choice.calculation.empty());
    }
    return result;
}

std::string Window::removeSuggestion(const std::string& url)
{
    if (!fSelected || fSelected->unrecorded())
        return {};
    if (!fBrowser->changeHistory(*fSelected, [&](summit::Profile& records) { return records.RemoveSuggestion(url); }))
        return {};
    fBrowser->pages().refresh(summit::kHistoryPage);
    fBrowser->saveSoon();
    return "Removed from the history";
}

std::string Window::neverSuggest(const std::string& url)
{
    if (!fBrowser->fProfile.NeverSuggest(url))
        return {};
    fBrowser->saveSoon();
    return "The address field no longer suggests " + (AddressHost(url).empty() ? url : AddressHost(url)) + ". Preferences › Privacy lists these sites.";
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
    if (tab.unrecorded() || tab.fHTTPStatus >= 400 || url.empty() || (!tab.fSafetyToken.empty() && tab.fSafetyURL == url)) {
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
