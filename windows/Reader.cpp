#include "Browser.h"
#include "Menu.h"
#include "Script.h"
#include "Translation.h"
#include "core/Address.h"
#include "core/ReaderScripts.h"
#include "core/ReaderLook.h"
#include "Preferences.h"
#include <nlohmann/json.hpp>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>

// Reader view (#745, docs/reader-mode.md): the shared probe says whether a
// page is an article, and the shared extraction makes the document that is
// shown in the page's place, at the page's address.
namespace summit::win {
namespace {
constexpr wchar_t kWorld[] = L"summit-reader";
constexpr size_t kMostText = 4000000;

bool web(const std::string& url) { return url.starts_with("https://") || url.starts_with("http://"); }

void open(Tab& tab, bool byItself)
{
    // A restore sent now runs before the extraction.
    tab.window.app.translation->beforeReader(tab);
    static const auto extraction = MakeReaderExtractScript(builtIn(L"READABILITY"), builtIn(L"PURIFY"), builtIn(L"READEREXTRACT"));
    askWorld(tab, kWorld, extraction, [visit = tab.visit, byItself](Tab& tab, std::optional<std::string> answer) {
        if (tab.visit != visit || tab.readerActive) return;
        const auto article = answer && answer->size() <= kMostText ? nlohmann::json::parse(*answer, nullptr, false) : nlohmann::json();
        const auto text = [&](const char* name) { return article.is_object() && article.contains(name) && article[name].is_string() ? article[name].get<std::string>() : std::string(); };
        const auto html = text("html");
        if (html.empty() || text("url") != tab.record.url) {
            if (!byItself && tab.window.tab() == &tab) tab.window.showToast(L"This page has no article for Reader view.");
            return;
        }
        // Not opened by itself again for this page.
        tab.readerShown = tab.record.url;
        tab.readerLoading = true;
        // The article's address is the page's own: history, bookmarks and the
        // session know only that. Its content policy allows no scripts.
        auto address = adopt(WKURLCreateWithUTF8CString(tab.record.url.c_str()));
        WKPageLoadAlternateHTMLString(tab.page, wkString(wide(WithReaderLook(html, tab.window.app.profile.readerLook))).get(), address.get(), address.get());
    });
}
}

void Tab::probeReader()
{
    if (readerActive || failed || !page || !web(record.url)) return;
    static const auto probe = "String(" + MakeReaderProbeScript(builtIn(L"READERPROBE")) + ")";
    askWorld(*this, kWorld, probe, [seen = visit](Tab& tab, std::optional<std::string> answer) {
        if (tab.visit != seen || tab.readerActive || !answer || *answer != "true") return;
        tab.readerAvailable = true;
        tab.window.noticeChanged(tab);
        // Private windows start from the defaults (#463).
        if (tab.unrecorded() || !tab.readerShown.empty()) return;
        const auto& shields = tab.window.app.profile.siteShields;
        if (const auto found = shields.find(CrossSiteCookieSite(tab.record.url)); found != shields.end() && found->second.readerAlways) open(tab, true);
    });
}

void Tab::toggleReader()
{
    if (!page || failed) return;
    if (readerActive) navigate(record.url);
    else if (!web(record.url)) window.showToast(L"Reader view shows articles of web pages.");
    else if (!loading) open(*this, false);
}

bool Window::readerAlways() const
{
    const auto& shields = app.profile.siteShields;
    const auto found = shields.find(CrossSiteCookieSite(tab()->record.url));
    return found != shields.end() && found->second.readerAlways;
}

void Window::setReaderAlways(bool on)
{
    const auto site = CrossSiteCookieSite(tab()->record.url);
    if (site.empty() || unrecorded()) return;
    auto& shields = app.profile.siteShields;
    shields[site].readerAlways = on;
    if (shields[site].empty()) shields.erase(site);
    app.schedule();
    if (on && !tab()->readerActive) tab()->toggleReader();
    showToast(on ? L"Articles of " + wide(site) + L" open in Reader view." : L"Articles of " + wide(site) + L" open as they are.");
}

// For all articles, also those that are open (#1366).
void Application::setReaderLook(const std::function<void(ReaderLook&)>& change)
{
    auto look = profile.readerLook;
    change(look);
    look = CleanReaderLook(look);
    if (look == profile.readerLook) return;
    profile.readerLook = look;
    schedule();
    const auto script = ReaderLookScript(look);
    for (const auto& window : windows)
        for (const auto& tab : window->tabs) if (tab->page && tab->readerActive) askWorld(*tab, kWorld, script, {});
    refreshPreferences();
}

// The menu of the book button.
void Window::readerMenu(POINT point)
{
    PopupMenu menu;
    menu.add(tab()->readerActive ? L"Leave &Reader view" : L"&Reader view", [this] { tab()->toggleReader(); });
    menu.add(L"&Always use Reader on this site", [this] { setReaderAlways(!readerAlways()); }, !unrecorded(), readerAlways());
    menu.separator();
    const auto& look = app.profile.readerLook;
    const auto choices = [&](const wchar_t* title, const auto& all, std::string ReaderLook::* part) {
        auto list = menu.sub(title);
        for (const auto& each : all)
            list.add(wide(each.label), [this, id = std::string(each.id), part] { app.setReaderLook([&](ReaderLook& look) { look.*part = id; }); }, true, look.*part == each.id, true);
    };
    choices(L"&Colors", kReaderThemes, &ReaderLook::theme);
    choices(L"&Font", kReaderFonts, &ReaderLook::font);
    choices(L"&Width", kReaderWidths, &ReaderLook::width);
    for (const bool larger : { true, false })
        menu.add(larger ? L"&Larger text" : L"&Smaller text", [this, larger] { app.setReaderLook([&](ReaderLook& look) { look.size = ReaderSizeStep(look.size, larger); }); }, ReaderSizeStep(look.size, larger) != look.size);
    menu.show(hwnd, point);
}
}
