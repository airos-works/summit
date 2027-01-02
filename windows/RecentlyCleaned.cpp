#include "Browser.h"
#include "Containers.h"
#include "Menu.h"
#include "OwnPages.h"
#include "core/SpaceLock.h"
#include "core/Tor.h"
#include <ctime>

// Recently cleaned (#1041, #1355): the tabs that were closed for the person, in
// a submenu of History with the newest, and on a page with all of them.
namespace summit::win {

// ---- The page ----

CleanedPage::CleanedPage(Application& app) : fApp(app), fToken(BookmarkPageToken(tor::NewSecret())) { }

std::string CleanedPage::render(const std::string&)
{
    return RenderArchivePage(SelectArchivePage(fApp.profile), std::time(nullptr), [](const std::string&) { return std::string(); }, fToken);
}

void CleanedPage::changed()
{
    fApp.schedule();
    // The file too, when no tab shows it: what went is not to stay there.
    if (std::error_code none; fs::exists(fApp.path.parent_path() / L"Pages" / L"archive.html", none)) fApp.bookmarkPages->file(kArchivePage);
    fApp.bookmarkPages->reload(kArchivePage);
}

void CleanedPage::clear()
{
    const std::function<void(Profile&)> clear = [](Profile& copy) { copy.ClearCleanedTabs(); };
    clear(fApp.profile);
    if (fApp.writable) {
        // Out of the profile's copies as well, as when history is cleared.
        fApp.save();
        if (!fApp.writer.Flush().empty()) fApp.scrubWhenSaved.push_back(clear);
        Profile::ScrubBackups(fApp.path, clear);
    }
    changed();
}

void CleanedPage::act(Tab& tab, const std::string& text)
{
    const auto link = ParseArchivePageLink(text);
    if (!link || link->token != fToken || tab.window.privateMode) return;
    if (link->action == "clear") return clear();
    auto page = fApp.profile.TakeCleanedTab(link->id);
    if (!page) return;
    changed();
    if (link->action != "open") return;
    if (!tab.window.openCleaned(std::move(*page), true)) tab.window.showToast(L"Not opened: its container is no longer there.");
}

// In its container, or not at all.
bool Window::openCleaned(PageRecord page, bool select)
{
    const auto container = ContainerOf(page);
    if (container && !(app.containers && app.containers->find(container))) return false;
    page.visited = 0;
    if (auto* opened = open(std::move(page), select, nullptr, nullptr, container)) opened->placed = true;
    return true;
}

// ---- The menu ----

// cleanedShown is what the items stand for; the list itself may change while
// the menu is open.
void Window::cleanedMenu(HMENU history)
{
    cleanedShown.clear();
    if (privateMode) return;
    const auto& cleaned = app.profile.recentlyCleaned;
    auto menu = CreatePopupMenu();
    size_t all = 0;
    for (auto page = cleaned.rbegin(); page != cleaned.rend(); ++page) {
        if (!spacelock::MayShow(app.profile, *page)) continue;
        if (++all > CleanedTabLimit) continue;
        const auto id = CleanedTab + unsigned(cleanedShown.size());
        cleanedShown.push_back(ArchiveID(*page));
        AppendMenuW(menu, MF_STRING, id, PopupMenu::plain(label(*page)).c_str());
        MENUITEMINFOW item { sizeof(item) };
        item.fMask = MIIM_BITMAP;
        item.hbmpItem = pageIcon(page->url, px(16), false);
        if (item.hbmpItem) SetMenuItemInfoW(menu, id, FALSE, &item);
    }
    if (all) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ShowCleaned, L"&Show all");
    if (all && all <= CleanedTabLimit) AppendMenuW(menu, MF_STRING, CleanedAll, (L"&Reopen all (" + std::to_wstring(all) + L")").c_str());
    AppendMenuW(menu, MF_STRING | (all ? 0 : MF_GRAYED), CleanedClear, L"&Clear this list");
    AppendMenuW(history, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), L"Recently cl&eaned");
}

bool Window::cleanedCommand(unsigned id)
{
    if (id != ShowCleaned && id != CleanedAll && id != CleanedClear && (id < CleanedTab || id >= CleanedTab + CleanedTabLimit)) return false;
    if (privateMode) return true;
    if (id == ShowCleaned) BookmarkPages::show(*this, kArchivePage);
    else if (id == CleanedClear) {
        app.cleanedPage->clear();
        showToast(L"Cleared the list of cleaned tabs.");
    } else {
        const auto shown = id == CleanedAll ? cleanedShown : id - CleanedTab < cleanedShown.size() ? std::vector { cleanedShown[id - CleanedTab] } : std::vector<std::string>();
        // Newest first; the first is shown, the others load when they are.
        bool first = true, lost = false;
        for (const auto& one : shown)
            if (auto page = app.profile.TakeCleanedTab(one)) {
                if (openCleaned(std::move(*page), first)) first = false;
                else lost = true;
            }
        app.cleanedPage->changed();
        if (lost) showToast(L"Not opened: its container is no longer there.");
    }
    return true;
}

// Undo brought a cleaned tab back: it is no longer in the list.
void Window::cleanedReturned(const std::string& url, uint32_t container)
{
    auto& cleaned = app.profile.recentlyCleaned;
    const auto found = std::ranges::find_if(cleaned.rbegin(), cleaned.rend(), [&](const auto& page) { return page.url == url && ContainerOf(page) == container; });
    if (found == cleaned.rend()) return;
    cleaned.erase(std::next(found).base());
    app.cleanedPage->changed();
}
}
