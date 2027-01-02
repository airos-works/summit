#include "Browser.h"
#include "Containers.h"
#include "DialogLook.h"
#include "Menu.h"
#include "core/ContainerHistory.h"
#include "core/PlaceLinks.h"
#include "core/SpaceLock.h"
#include <algorithm>
#include <commctrl.h>

// The links of a space, a folder of pins or a group of tabs (#1363). What is
// in them is core/PlaceLinks.h's.
namespace summit::win {
// The open pages of the ordinary windows that are no pins, by space.
std::map<std::string, std::vector<PageRecord>> Application::openInSpaces() const
{
    std::map<std::string, std::vector<PageRecord>> open;
    for (const auto& window : windows) {
        if (window->closing || !window->spacesOn()) continue;
        for (const auto& entry : window->strip.tabs)
            if (const auto* item = window->findTab(entry.id); item && !item->unrecorded() && !item->lockedAway() && !entry.pinned) open[window->spaceOf(*item).id].push_back(item->answeredPage());
    }
    return open;
}

void Window::copyLinks(const std::vector<BookmarkNode>& links)
{
    const auto text = LinksMarkdown(links);
    if (text.empty()) return showToast(L"There are no links here.");
    copyText(hwnd, wide(text));
    std::function<size_t(const std::vector<BookmarkNode>&)> pages = [&](const auto& nodes) {
        size_t all = 0;
        for (const auto& node : nodes) all += node.folder ? pages(node.children) : 1;
        return all;
    };
    const auto count = pages(links);
    showToast(L"Copied " + std::to_wstring(count) + (count == 1 ? L" link." : L" links."));
}

void Window::copySpaceLinks(const std::string& space)
{
    if (!spacesOn() || !spacelock::MayShow(app.profile, space)) return;
    auto links = PinLinks(app.profile, space);
    const auto open = app.openInSpaces();
    if (const auto here = open.find(space); here != open.end())
        for (auto& tab : TabLinks(here->second)) links.push_back(std::move(tab));
    copyLinks(links);
}

void Window::exportSpaces()
{
    if (!spacesOn()) return;
    bool locked = false;
    const auto html = SpacesFile(app.profile, app.openInSpaces(), &locked);
    saveLinksFile(L"Export spaces", L"spaces.html", [html] { return html; },
        locked ? L"Exported the spaces, without those that are locked, to " : L"Exported the spaces to ");
}

// Loads every pin in a folder and shows the first.
void Window::openPinsIn(const std::string& folder)
{
    const auto pins = PinsIn(app.profile, folder);
    if (pins.empty()) return;
    // One question for all whose container is missing, not for each.
    const auto asks = [&](const PlacedPin& pin) { return app.containerOfPin(pin.id) == kUnknownContainer; };
    const auto missing = size_t(std::ranges::count_if(pins, asks));
    bool without = false;
    if (missing) {
        const auto text = wide(MissingContainersText(missing, pins.size()));
        const auto yes = wide(kOpenWithoutContainer);
        const TASKDIALOG_BUTTON buttons[] { { IDYES, yes.c_str() }, { IDNO, L"Leave closed" } };
        TASKDIALOGCONFIG config { sizeof(config) };
        config.hwndParent = hwnd;
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        config.pszWindowTitle = L"Summit";
        config.pszMainInstruction = L"Open all";
        config.pszContent = text.c_str();
        config.cButtons = missing < pins.size() ? 2 : 1;
        config.pButtons = buttons;
        config.nDefaultButton = IDCANCEL;
        int answer = 0;
        const auto owner = id;
        auto& all = app;
        if (FAILED(showTaskDialog(&config, &answer, nullptr, nullptr)) || (answer != IDYES && answer != IDNO)
            || std::ranges::none_of(all.windows, [owner](const auto& each) { return each->id == owner && !each->closing; })) return;
        without = answer == IDYES;
    } else if (pins.size() > kOpenAllAsks && !askQuestion(hwnd, L"Open all", L"Open all " + std::to_wstring(pins.size()) + L" pages of this folder?", L"Open all")) return;
    int64_t first = 0;
    for (const auto& pin : pins) {
        if (asks(pin)) {
            if (!without) continue;
            OpenPinWithoutContainer(app.profile, pin.id);
            app.schedule();
        }
        auto* made = usePin(pin.id);
        if (!made) continue;
        if (!first) first = made->id;
        if (made->unloaded()) made->load();
    }
    if (app.containers) app.containers->findAgain();
    if (first) selectTab(first);
}
}
