#include "Menu.h"
#include "Preferences.h"
#include "Script.h"
#include "core/SiteSearch.h"

namespace summit::win {
namespace {
// The page fetches its own description, with its session and its rules.
constexpr char kFetch[] = R"JS(
const reply = await fetch(address, { credentials: 'same-origin', signal: AbortSignal.timeout(10000) });
if (!reply.ok) return '';
const reader = reply.body.getReader(), parts = [];
for (let size = 0; ;) {
    const { done, value } = await reader.read();
    if (done) break;
    size += value.length;
    if (size > limit) { reader.cancel(); return ''; }
    parts.push(value);
}
return await new Blob(parts).text();
)JS";

void refused(Tab& tab, const std::wstring& why)
{
    tab.window.showToast(why, L"Add your own…", [] {
        showPreferences("search", "own-search-engines");
        editEngine(*Application::shared, {});
    });
}

void fetchEngine(Tab& tab, const OpenSearchLink& link)
{
    callPage(tab, kFetch, { { L"address", link.url }, { L"limit", std::to_string(kMaxOpenSearchBytes) } }, [title = link.title](Tab& tab, std::optional<std::string> text) {
        std::string error;
        auto engine = text && !text->empty() ? ParseOpenSearch(*text, error) : std::nullopt;
        if (!engine) return refused(tab, L"This page’s search engine could not be read.");
        if (engine->name.empty()) engine->name = title;
        editEngine(*Application::shared, *engine, tab.window.hwnd);
    });
}
}

void addPageEngine(Window& window)
{
    auto* tab = window.tab();
    if (!tab || window.privateMode || !window.webPage()) return;
    askPage(*tab, kOpenSearchLinksScript, [](Tab& tab, std::optional<std::string> text) {
        const auto links = text ? ParseOpenSearchLinks(*text, tab.record.url) : std::vector<OpenSearchLink>();
        if (links.empty()) return refused(tab, L"This page has no search engine of its own to add.");
        if (links.size() == 1) return fetchEngine(tab, links[0]);
        PopupMenu menu;
        for (const auto& link : links)
            menu.add(PopupMenu::plain(wide(link.title.empty() ? link.url : link.title)), [id = tab.id, link] { if (auto* tab = tabWithID(id)) fetchEngine(*tab, link); });
        POINT at { tab.window.addressRect.left, tab.window.addressRect.bottom };
        ClientToScreen(tab.window.hwnd, &at);
        menu.show(tab.window.hwnd, at);
    });
}
}
