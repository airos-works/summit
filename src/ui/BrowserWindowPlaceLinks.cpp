// The links of a space, a folder of pins or a tab group as a list for the
// clipboard, the spaces as a file of bookmarks, and all pins of a folder at
// once (#1363, core/PlaceLinks.h).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "BookmarkImport.h"
#include "SourceView.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "FileWork.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/ContainerHistory.h"
#include "core/PlaceLinks.h"
#include "core/Wording.h"
#include "core/Spaces.h"
#include <algorithm>
#include <Alert.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <Path.h>
#include <StringView.h>

namespace summit {
// The open tabs of all ordinary windows that are no pins, by space: as the
// session keeps them, so nothing of a tab off the record.
std::map<std::string, std::vector<PageRecord>> BrowserWindow::TabsOfSpaces()
{
    SaveSession();
    std::map<std::string, std::vector<PageRecord>> spaces;
    for (const auto& window : fShared->OpenWindows())
        for (size_t i = window.pinned; i < window.tabs.size(); ++i) {
            const auto& tab = window.tabs[i];
            // An https site that has not answered yet.
            if (tab.title.empty() && tab.sessionState.empty() && tab.url.starts_with("https://")) continue;
            spaces[ResolveSpace(fSpaceList, i < window.tabSpaces.size() ? window.tabSpaces[i] : std::string()).id].push_back(tab);
        }
    return spaces;
}

void BrowserWindow::CopyLinks(const std::vector<BookmarkNode>& links)
{
    const auto text = LinksMarkdown(links);
    if (!text.empty()) CopyToClipboard(text);
    fStatus->SetText(text.empty() ? "There are no links to copy." : "Copied the links as a list.");
}

void BrowserWindow::CopySpaceLinks(const std::string& space)
{
    auto links = fShared->Read([&](const Profile& profile) { return PinLinks(profile, space); });
    for (auto& tab : TabLinks(TabsOfSpaces()[space])) links.push_back(std::move(tab));
    CopyLinks(links);
}

void BrowserWindow::CopyGroupLinks(int64 group)
{
    std::vector<PageRecord> pages;
    for (const auto& tab : fTabs) {
        if (!InGroup(tab, group) || tab.offTheRecord) continue;
        if (auto page = ListedPage(tab)) {
            page->tabName = tab.name;
            pages.push_back(std::move(*page));
        }
    }
    CopyLinks(TabLinks(pages, TabGroupTitle(group)));
}

void BrowserWindow::OpenPinsIn(const std::string& folder, int32 answer)
{
    const auto pins = fShared->Read([&](const Profile& profile) { return PinsIn(profile, folder); });
    // Not those whose question is on show.
    const auto asks = [&](const PlacedPin& pin) { return PinContainer(pin.id) == kUnknownContainer; };
    const size_t missing = std::count_if(pins.begin(), pins.end(), asks);
    if ((missing || pins.size() > kOpenAllAsks) && !answer) {
        const std::string without = PlatformCase(kOpenWithoutContainer);
        auto* alert = !missing ? new BAlert("Open all", ("Open all " + std::to_string(pins.size()) + " pinned tabs of this folder?").c_str(),
                "Cancel", "Open all")
            : missing == pins.size() ? new BAlert("Open all", MissingContainersText(missing, pins.size()).c_str(), "Cancel", without.c_str())
            : new BAlert("Open all", MissingContainersText(missing, pins.size()).c_str(), "Cancel", "Leave closed", without.c_str());
        alert->SetShortcut(0, B_ESCAPE);
        auto* open = new BMessage(kPinCommand);
        open->AddString("action", "open-all");
        open->AddInt64("id", PinNumber(folder));
        // What its buttons say, in their order.
        open->AddInt32("answer", 0);
        if (missing < pins.size()) open->AddInt32("answer", 1);
        if (missing) open->AddInt32("answer", 2);
        alert->Go(new BInvoker(open, this));
        return;
    }
    // In the background; the tab on show stays.
    for (const auto& pin : pins) {
        if (asks(pin)) {
            if (answer != 2) continue;
            KeepPinAnswer(pin.id, true);
        }
        if (!UsePin(PinNumber(pin.id))) continue;
        for (auto& tab : fTabs)
            if (tab.pinID == pin.id && !tab.deferredURL.empty()) {
                if (HoldPage(tab)) break;
                LoadDeferredTab(tab);
                break;
            }
    }
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::ExportSpaces()
{
    if (!fSpacesPanel) {
        BMessenger target(this);
        fSpacesPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, new BMessage(kExportSpacesChosen));
        fSpacesPanel->Window()->SetTitle("Summit: Export spaces");
        fSpacesPanel->SetSaveText("spaces.html");
        if (BPath home; find_directory(B_USER_DIRECTORY, &home) == B_OK) fSpacesPanel->SetPanelDirectory(home.Path());
    }
    fSpacesPanel->SetSaveText("spaces.html");
    fSpacesPanel->Show();
}

void BrowserWindow::ExportSpacesTo(const BMessage& message)
{
    entry_ref directory;
    const std::string name = message.GetString("name", "");
    if (message.FindRef("directory", &directory) != B_OK || name.empty()) return;
    BPath path(&directory);
    if (path.InitCheck() != B_OK || path.Append(name.c_str()) != B_OK) return;
    const auto tabs = TabsOfSpaces();
    bool locked = false;
    auto html = fShared->Read([&](const Profile& profile) { return SpacesFile(profile, tabs, &locked); });
    WorkOnFile(BMessenger(this), [html = std::move(html), locked, path = std::string(path.Path()), name] {
        const auto error = WriteBookmarksFile(path, html);
        BMessage done(kFileWorkDone);
        if (!error.empty()) done.AddString("error", ("Could not export the spaces: " + error).c_str());
        else done.AddString("text", ("Exported the spaces to " + name + (locked ? ", without the locked ones." : ".")).c_str());
        return done;
    });
}
}
#endif
