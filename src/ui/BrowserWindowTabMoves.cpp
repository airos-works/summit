// Tabs that go to another window or profile, windows merged into one (#733),
// and pages dropped on the window (#734); docs/browser-ui.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "Profiles.h"
#include "core/Address.h"
#include <Application.h>
#include <Menu.h>
#include <MenuItem.h>
#include <StringView.h>
#include <algorithm>

namespace summit {
namespace {
std::string WindowLabel(const std::string& title)
{
    if (title.size() <= 60) return title.empty() ? "Untitled" : title;
    size_t cut = 60;
    while (cut && (static_cast<unsigned char>(title[cut]) & 0xC0) == 0x80) --cut;
    return title.substr(0, cut) + "…";
}
bool CanMoveToProfile(const std::string& url)
{
    return url.starts_with("http://") || url.starts_with("https://") || url.starts_with("file://");
}
}

void BrowserWindow::FillMoveTabMenu(BMenu* menu, int64 id, const std::vector<PeerWindow>& others)
{
    // Each window by the tab it shows.
    for (const auto& other : others) {
        auto* move = new BMessage(kMoveTabToWindow);
        if (id) move->AddInt64("id", id);
        move->AddMessenger("target", other.window);
        menu->AddItem(new BMenuItem(WindowLabel(other.title).c_str(), move));
    }
    menu->SetTargetForItems(this);
}

void BrowserWindow::AddMoveTabItems(BMenu* menu, const Tab& tab)
{
    if (!fWebApp.empty()) return;
    if (const auto others = PeerWindows(); !others.empty()) {
        auto* windows = new BMenu("Move Tab to Window");
        FillMoveTabMenu(windows, tab.id, others);
        auto* item = new BMenuItem(windows);
        item->SetEnabled(!tab.offTheRecord);
        menu->AddItem(item);
    }
    // Only its address goes: a profile has cookies and storage of its own.
    const auto profiles = KnownProfiles();
    if (fPrivate || profiles.entries.size() < 2) return;
    auto* list = new BMenu("Move Tab to Profile");
    for (const auto& entry : profiles.entries) {
        if (entry.id == CurrentProfileID()) continue;
        auto* move = new BMessage(kMoveTabToProfile);
        move->AddInt64("id", tab.id);
        move->AddString("profile", entry.id.c_str());
        list->AddItem(NewColorMenuItem(entry.name.c_str(), move, ProfileRGB(entry.color)));
    }
    list->SetTargetForItems(this);
    auto* item = new BMenuItem(list);
    item->SetEnabled(!tab.offTheRecord && CanMoveToProfile(tab.ShownURL()));
    menu->AddItem(item);
}

void BrowserWindow::MoveAllTabs(const BMessenger& target)
{
    if (fClosingWindow || !target.IsValid() || target == BMessenger(this)) return;
    if (fPreview.page) FinishLinkPreview(fPreview.page, false);
    std::vector<int64> ids;
    for (const auto& tab : fTabs) if (!tab.offTheRecord) ids.push_back(tab.id);
    fMergingAway = true;
    for (const int64 id : ids) DetachTab(id, target);
    fMergingAway = false;
    // The last one closes the window, unless off-the-record tabs stay.
    if (fTabs.empty()) return;
    if (!FindTabByID(fSelected)) SelectAfterRemoval(fTabs.front().id);
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::MoveTabToProfile(int64 id, const std::string& profile)
{
    const auto* tab = FindTabByID(id);
    if (!tab || fPrivate || tab->offTheRecord || !CanMoveToProfile(tab->ShownURL())) return;
    std::string error;
    if (StartProfile(profile, false, error, tab->ShownURL()) != B_OK) {
        fStatus->SetText(("Could not open the profile: " + error).c_str());
        return;
    }
    BMessage close(kCloseTab);
    close.AddInt64("id", id);
    PostMessage(&close);
}

bool BrowserWindow::DropItems(const BMessage& message, int64 before)
{
    const auto items = ReadDroppedItems(message);
    if (items.urls.empty() && items.packages.empty()) return false;
    BMessage open(kDropPages);
    for (const auto& url : items.urls) open.AddString("url", url.c_str());
    for (const auto& package : items.packages) open.AddRef("refs", &package);
    open.AddInt64("before", before);
    TabMoveMessage(open);
    return true;
}

// Files that a page does not take open in tabs beside it; the engine by itself
// would open them in the page's place. A message of its own, as an engine that
// does not know the setting refuses the whole message.
void BrowserWindow::TakeDroppedFiles(BWebKitView* view)
{
#ifdef B_WEBKIT_HAS_FILES_NOT_TAKEN
    if (!view) return;
    BMessage settings;
    settings.AddBool("droppedFilesToHost", true);
    view->SetPageSettings(settings);
#else
    (void)view;
#endif
}

void BrowserWindow::OpenFilesNotTaken(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    BMessage files(B_SIMPLE_DATA);
    const char* path = nullptr;
    entry_ref ref;
    for (int32 i = 0; message.FindString("path", i, &path) == B_OK; ++i)
        if (get_ref_for_path(path, &ref) == B_OK) files.AddRef("refs", &ref);
    // Right after the page's tab; the sidebar's page has none.
    int64 before = 0;
    if (const auto* tab = FindTab(sender)) {
        const auto next = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& other) { return other.id == tab->id; }) + 1;
        if (next != fTabs.end()) before = next->id;
    }
    DropItems(files, before);
}

void BrowserWindow::OpenDroppedPages(const std::vector<std::string>& urls, int64 before)
{
    auto at = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == before; });
    // Between two tabs of a group, the pages join it.
    const int64 group = at != fTabs.end() && at != fTabs.begin() ? CommonGroup((at - 1)->group, at->group) : 0;
    int32 index = at == fTabs.end() ? int32(fTabs.size()) : int32(at - fTabs.begin());
    const int32 pinned = int32(std::count_if(fTabs.begin(), fTabs.end(), [](const Tab& tab) { return tab.pinned; }));
    index = std::max(index, pinned);
    bool first = true;
    for (const auto& url : urls) {
        const size_t count = fTabs.size();
        const int64 id = fNextID;
        // The first is shown; the others wait behind it.
        CreateTab(url, first, nullptr, index);
        if (fTabs.size() == count) continue;
        if (auto* tab = FindTabByID(id); tab && group) tab->group = group;
        first = false;
        ++index;
    }
    if (!first) Activate();
    RefreshChrome();
    SaveSession();
}

bool BrowserWindow::TabMoveMessage(const BMessage& message)
{
    switch (message.what) {
    case kMoveTabToWindow: {
        BMessenger target;
        const int64 id = message.GetInt64("id", 0) ? message.GetInt64("id", 0) : SelectedTabID();
        if (message.FindMessenger("target", &target) == B_OK && target.IsValid() && id != fPreview.page) DetachTab(id, target);
        return true;
    }
    case kMoveTabToProfile: MoveTabToProfile(message.GetInt64("id", 0), message.GetString("profile", "")); return true;
    case kMergeWindows:
        for (const auto& other : PeerWindows()) {
            BMessage move(kMoveAllTabs);
            move.AddMessenger("target", BMessenger(this));
            other.window.SendMessage(&move);
        }
        return true;
    case kMoveAllTabs: {
        BMessenger target;
        if (message.FindMessenger("target", &target) == B_OK) MoveAllTabs(target);
        return true;
    }
    case kDropPages: {
        std::vector<std::string> urls;
        for (int32 i = 0; const char* url = message.GetString("url", i, nullptr); ++i) urls.push_back(url);
        if (!urls.empty()) OpenDroppedPages(urls, message.GetInt64("before", 0));
        entry_ref ref;
        // One question at a time.
        if (message.FindRef("refs", &ref) == B_OK) {
            BMessage install(kDropExtension);
            install.AddRef("refs", &ref);
            be_app->PostMessage(&install);
        }
        return true;
    }
    }
    return false;
}
}
#endif
