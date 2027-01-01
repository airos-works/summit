// Summit for Linux: the links of spaces, folders of pins and tab groups
// (#1363): core/PlaceLinks.h makes the texts. docs/linux.md.
#include "Browser.h"

#include "FileWork.h"
#include "core/PlaceLinks.h"
#include "core/TabHygiene.h"

#include <filesystem>

namespace summit::desktop {

namespace {

void CopyLinks(Window& window, const std::vector<summit::BookmarkNode>& links)
{
    if (!window.delegate())
        return;
    const std::string text = summit::LinksMarkdown(links);
    if (!text.empty())
        window.delegate()->copyText(text);
    window.delegate()->notice(text.empty() ? "There are no links to copy" : "Copied the links");
}

} // namespace

summit::PageRecord Window::linkOf(const Tab& tab) const
{
    summit::PageRecord record;
    record.url = tab.closedURL();
    record.title = tab.title();
    record.tabName = tab.name();
    return record;
}

void Window::copySpaceLinks(const std::string& space)
{
    if (!spacesOn())
        return;
    auto links = summit::PinLinks(fBrowser->profile(), space);
    std::vector<summit::PageRecord> tabs;
    for (const auto& tab : fTabs)
        if (!tab->fPinned && inSpace(*tab, space))
            tabs.push_back(linkOf(*tab));
    for (auto& link : summit::TabLinks(tabs))
        links.push_back(std::move(link));
    CopyLinks(*this, links);
}

void Window::copyFolderLinks(const std::string& folder)
{
    const auto* place = pinsOn() ? fBrowser->placeOfPin(folder) : nullptr;
    if (!place)
        return;
    summit::BookmarkNode node;
    node.title = pinFolderTitle(folder);
    node.folder = true;
    node.children = summit::PinLinks(fBrowser->profile(), std::string(place->space), folder);
    CopyLinks(*this, node.children.empty() ? std::vector<summit::BookmarkNode> { } : std::vector { node });
}

// With the groups in it, as folders.
std::vector<summit::BookmarkNode> Window::groupLinks(int64_t id) const
{
    std::vector<summit::PageRecord> tabs;
    for (const auto& tab : fTabs)
        if (tab->fGroup == id)
            tabs.push_back(linkOf(*tab));
    summit::BookmarkNode node;
    node.title = groupTitle(id);
    node.folder = true;
    node.children = summit::TabLinks(tabs);
    for (const auto& group : groups())
        if (group.parent == id)
            for (auto& inner : groupLinks(group.id))
                node.children.push_back(std::move(inner));
    return node.children.empty() ? std::vector<summit::BookmarkNode> { } : std::vector { node };
}

void Window::copyGroupLinks(int64_t id)
{
    CopyLinks(*this, groupLinks(id));
}

void Window::openPinFolder(const std::string& folder)
{
    if (!pinsOn() || !fDelegate)
        return;
    const auto pins = summit::PinsIn(fBrowser->profile(), folder);
    if (pins.empty())
        return;
    auto open = [browser = fBrowser, id = fId, folder](bool yes) {
        if (!yes)
            return;
        for (const auto& window : browser->windows()) {
            if (window->id() != id || !window->pinsOn())
                continue;
            // Those there are now: the question can have stood for a while.
            const auto pins = summit::PinsIn(browser->profile(), folder);
            for (const auto& pin : pins)
                if (Tab* tab = window->usePin(pin.id))
                    browser->ensurePage(*tab);
            if (!pins.empty())
                window->showPin(pins.front().id);
            return;
        }
    };
    if (pins.size() <= summit::kOpenAllAsks)
        open(true);
    else
        fDelegate->confirmWithOption("Open " + std::to_string(pins.size()) + " Pages?", "The folder “" + pinFolderTitle(folder) + "” has " + std::to_string(pins.size()) + " pins. Each opens in a tab of its own.",
            "Open All", "", [open](bool yes, bool) { open(yes); });
}

void Browser::exportSpacesIn(Window& window)
{
    if (!window.fDelegate || !window.spacesOn())
        return;
    const uint64_t id = window.id();
    window.fDelegate->chooseFile("Export Spaces", true, "spaces.html", [this, id](const std::string& path) {
        if (path.empty() || fQuitting)
            return;
        // What is open in all windows. What leaves no record is in no file.
        std::map<std::string, std::vector<summit::PageRecord>> tabs;
        for (const auto& open : fWindows) {
            if (!open->spacesOn())
                continue;
            for (const auto& tab : open->fTabs)
                if (!tab->fPinned && tab->mayRecord() == summit::TabRecord::Allowed)
                    tabs[summit::ResolveSpace(fSpaces, tab->fSpace).id].push_back(open->linkOf(*tab));
        }
        bool locked = false;
        auto html = std::make_shared<std::string>(summit::SpacesFile(fProfile, tabs, &locked));
        WorkOnFile(path, [path, html, locked] {
            if (const auto error = WriteWholeFile(path, *html); !error.empty())
                return "Could not export the spaces: " + error;
            return "Exported the spaces to " + std::filesystem::path(path).filename().string() + (locked ? ", without those that are locked" : "");
        }, [this, id](std::string message) { tell(id, message); });
    });
}

} // namespace summit::desktop
