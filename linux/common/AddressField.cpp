// Summit for Linux: what the address field offers and remembers (#722,
// core/AddressField.h), searching one site from it, and a page's own search
// engine (#721, core/SiteSearch.h). Shared by GNOME and KDE.
#include "common/Browser.h"
#include "common/SiteRequest.h"

#include "core/AddressField.h"
#include "core/SiteSearch.h"

#include <algorithm>
#include <ctime>

namespace summit::desktop {
namespace {

int64_t Milliseconds() { return g_get_monotonic_time() / 1000; }

} // namespace

summit::AddressMatches Window::addressMatches(const std::string& text, bool complete) const
{
    constexpr size_t kRows = 8;
    const auto& profile = fBrowser->fProfile;
    const auto now = std::time(nullptr);
    if (fSiteSearch.Active())
        return { {}, summit::SuggestPages(profile.history, profile.bookmarks.Pages(), fSiteSearch.Host() + " " + text, now, kRows) };
    auto matches = summit::MatchAddress(profile.history, profile.bookmarks.Pages(), text, now, kRows, complete);
    const auto typed = summit::Trim(text);
    if (!fPrivate && !fTor && !(fSelected && fSelected->offTheRecord()))
        summit::AddTypedRedirects(matches, profile.typedRedirects, text, kRows, complete);
    if (profile.bookmarks.ResolveKeyword(typed))
        return matches;
    summit::AddEmailSite(matches, typed, kRows);
    auto tabs = suggestibleTabs();
    std::stable_sort(tabs.begin(), tabs.end(), [this](const auto& a, const auto& b) {
        const auto* first = find(static_cast<uint64_t>(a.id));
        const auto* second = find(static_cast<uint64_t>(b.id));
        return first && second && first->fSelectionOrder > second->fSelectionOrder;
    });
    summit::AddOpenTabs(matches, tabs, typed, kRows);
    if (profile.openTabFirst)
        summit::PreferOpenTab(matches, tabs, typed, kRows);
    return matches;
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
    const char* uri = tab.fView ? webkit_web_view_get_uri(tab.fView) : nullptr;
    const std::string url = uri ? uri : "";
    // A warning in the page's place is not where the address led.
    if (tab.unrecorded() || url.empty() || (!tab.fSafetyToken.empty() && tab.fSafetyURL == url)) {
        fTypedRedirects.Closed(static_cast<int64_t>(tab.id()));
        return;
    }
    if (auto led = fTypedRedirects.Committed(static_cast<int64_t>(tab.id()), url, {}, Milliseconds());
        led && fProfile.RememberTypedRedirect(std::move(*led), std::time(nullptr)))
        saveSoon();
}

void Browser::typedTitled(Tab& tab)
{
    if (tab.unrecorded())
        return;
    if (auto led = fTypedRedirects.Titled(static_cast<int64_t>(tab.id()), tab.fUrl, tab.fTitle, Milliseconds());
        led && fProfile.RememberTypedRedirect(std::move(*led), std::time(nullptr)))
        saveSoon();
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
    webkit_web_view_evaluate_javascript(tab.fView, summit::kOpenSearchLinksScript, -1, "summit-search", nullptr, nullptr,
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
