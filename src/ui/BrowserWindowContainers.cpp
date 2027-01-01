// Containers without an extension in the browser window: temporary
// containers and the container new tabs open in (#634), and the website
// rules that send a site to its container (#635).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "Containers.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include "core/ContainerRules.h"
#include "core/Profile.h"
#include <Application.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <algorithm>
#include <cstdint>

namespace summit {

namespace {
rgb_color ContainerColor(const ContainerInfo& container)
{
    return { uint8(container.rgb >> 16), uint8(container.rgb >> 8), uint8(container.rgb), 255 };
}
}

BMessage* BrowserWindow::NewTemporaryContainerMessage(const BMessage& then) const
{
    auto* message = new BMessage(kNewTemporaryContainer);
    message->AddMessage("then", &then);
    return message;
}

BMenu* BrowserWindow::ContainerMenu(const char* label, uint32 what, const std::string& url, bool temporary) const
{
    auto* menu = new BMenu(label);
    if (temporary) {
        BMessage then(what);
        if (!url.empty()) then.AddString("url", url.c_str());
        auto* item = new BMenuItem("New temporary container", NewTemporaryContainerMessage(then));
        item->SetTarget(this);
        menu->AddItem(item);
    }
    bool separated = !temporary;
    for (const auto& container : Containers::Shared().List()) {
        if (!separated) { menu->AddSeparatorItem(); separated = true; }
        auto* invoke = new BMessage(what);
        invoke->AddUInt32("container", container.id);
        if (!url.empty()) invoke->AddString("url", url.c_str());
        auto* item = NewColorMenuItem(container.name.c_str(), invoke, ContainerColor(container));
        item->SetTarget(this);
        menu->AddItem(item);
    }
    return menu;
}

void BrowserWindow::ReportHeldContainers()
{
    if (fPrivate) return;
    std::set<uint32> held;
    for (const auto& tab : fTabs) if (tab.container) held.insert(tab.container);
    for (const auto& closed : fClosedTabs) if (closed.container) held.insert(closed.container);
    Containers::Shared().SetHeld(uint64(reinterpret_cast<uintptr_t>(this)), std::move(held));
}

bool BrowserWindow::GoneContainer(uint32 container) const
{
    return container && !ContainerContext(container);
}

void BrowserWindow::DropOfGoneContainers(std::vector<PageRecord>& pages)
{
    if (std::erase_if(pages, [this](const auto& page) { return GoneContainer(ContainerOf(page)); }))
        fStatus->SetText("Not reopened: its container has been removed.");
}

void BrowserWindow::ExpireClosedTemporaryTabs()
{
    fClosedTemporaryTimer.reset();
    const bigtime_t now = system_time();
    bigtime_t next = 0;
    auto& containers = Containers::Shared();
    std::erase_if(fClosedTabs, [&](const ClosedTab& closed) {
        if (!closed.container || !containers.IsTemporary(closed.container)) return false;
        if (now - closed.closed >= kClosedTemporaryTabLifetime) return true;
        const bigtime_t left = kClosedTemporaryTabLifetime - (now - closed.closed);
        if (!next || left < next) next = left;
        return false;
    });
    if (next) {
        BMessage expire(kExpireClosedTemporaryTabs);
        fClosedTemporaryTimer = std::make_unique<BMessageRunner>(BMessenger(this), &expire, next, 1);
    }
    ReportHeldContainers();
}

bool BrowserWindow::OpenNewTabInDefaultContainer(const BMessage& message)
{
    if (fPrivate || !fWebApp.empty() || message.HasString("url") || message.HasUInt32("container")) return false;
    // The window's space opens its new tabs in its container (#629).
    if (const uint32 container = SpaceContainer()) {
        BMessage then(message);
        then.AddUInt32("container", container);
        PostMessage(&then);
        return true;
    }
    const int64 choice = fShared->Read([](const Profile& profile) { return profile.newTabContainer; });
    if (choice == kNewTabsNoContainer) return false;
    BMessage then(message);
    if (choice == kNewTabsTemporary) {
        std::unique_ptr<BMessage> ask(NewTemporaryContainerMessage(then));
        ask->AddMessenger("reply", BMessenger(this));
        be_app->PostMessage(ask.get());
        return true;
    }
    // A container that is gone: none.
    if (choice < 0 || choice > UINT32_MAX || !ContainerContext(uint32(choice))) return false;
    then.AddUInt32("container", uint32(choice));
    PostMessage(&then);
    return true;
}

void BrowserWindow::ShowNewTabMenu(const BMessage& message)
{
    BPoint where;
    if (message.FindPoint("where", &where) != B_OK || IsClosing()) return;
    auto* menu = new CancellableMenu("new-tab", fMenusCancelled);
    auto* plain = new BMessage(kNewTab);
    // The New Tab button without the default container (#634).
    plain->AddUInt32("container", 0);
    menu->AddItem(new BMenuItem(fPrivate ? "New tab" : "New tab without container", plain));
    if (!fPrivate && fWebApp.empty()) {
        menu->AddItem(new BMenuItem("New temporary container tab", NewTemporaryContainerMessage(BMessage(kNewTab))));
        const auto list = Containers::Shared().List();
        if (!list.empty()) menu->AddSeparatorItem();
        for (const auto& container : list) {
            auto* invoke = new BMessage(kNewTab);
            invoke->AddUInt32("container", container.id);
            menu->AddItem(NewColorMenuItem(container.name.c_str(), invoke, ContainerColor(container)));
        }
        menu->AddSeparatorItem();
        auto* manage = new BMessage(kShowPreferences);
        manage->AddString("tab", "containers");
        menu->AddItem(new BMenuItem("Manage containers…", manage));
    }
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}

void BrowserWindow::ReopenInContainer(int64 id, uint32 container)
{
    auto* tab = FindTabByID(id);
    if (!tab || fPrivate || tab->offTheRecord || tab->container == container) return;
    if (container && !ContainerContext(container)) return;
    // The page's address in a new tab of the container beside it, which
    // replaces it (its data, cookies and history stay in the old one).
    const std::string url = tab->deferredURL.empty() ? tab->url : tab->deferredURL;
    int32 index = 0;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) index = int32(i) + 1;
    const bool selected = id == fSelected;
    const bool pinned = tab->pinned;
    const int64 group = tab->group;
    const int64 created = fNextID;
    CreateTab(url, selected, nullptr, index, 0, 0, 0, container);
    auto* opened = FindTabByID(created);
    // Not opened (too many tabs): the tab stays as it was.
    if (!opened) return;
    // The user chose the container: a website rule does not move the page
    // back until the user navigates in it.
    Containers::Shared().MarkRouted(opened->messenger);
    opened->group = pinned ? 0 : group;
    // By reference again: the new tab may have moved the list.
    if (tab = FindTabByID(id); tab && !tab->pinID.empty() && PinsOn()) PinToContainer(*tab, *opened);
    else if (pinned) {
        opened->pinned = true;
        opened->pinTarget = url;
        fWebKitContext->SetBrowserTabPinned(opened->view, true);
    }
    CloseTab(id);
    RefreshChrome();
}

void BrowserWindow::AlwaysOpenSiteIn(int64 id, uint32 container)
{
    const auto* tab = FindTabByID(id);
    if (!tab || fPrivate) return;
    const auto site = ContainerRuleSite(tab->url);
    if (site.empty()) return;
    BMessage rule(kManageContainers);
    rule.AddString("action", "rule");
    rule.AddString("host", site.c_str());
    rule.AddUInt32("container", container);
    be_app->PostMessage(&rule);
    // The page moves now, as its next visits will.
    if (container && tab->container != container) ReopenInContainer(id, container);
}

void BrowserWindow::RouteToContainer(const BMessage& message)
{
    BMessenger view;
    auto* source = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    const std::string url = message.GetString("url", "");
    const uint32 container = message.GetUInt32("container", 0);
    const auto info = Containers::Shared().Find(container);
    if (url.empty() || fPrivate) return;
    // The navigation was dropped: where the tab cannot open (the container
    // went meanwhile, too many tabs), the page loads where it was asked
    // for, kept there as the rule's own tab would be.
    auto loadHere = [&] {
        if (!source || IsClosing()) return;
        Containers::Shared().MarkRouted(source->messenger);
        LoadForPage(*source, url);
    };
    if (!info) {
        if (!message.GetBool("not_moved", false)) loadHere();
        return;
    }
    // A web app's window has no tabs: an ordinary window opens it.
    if (!fWebApp.empty() && !message.GetBool("not_moved", false)) {
        BMessage open(kNewTab);
        open.AddString("url", url.c_str());
        open.AddUInt32("container", container);
        be_app->PostMessage(&open);
        return;
    }
    if (message.GetBool("not_moved", false)) {
        // A form's data is not sent again without the user knowing: the
        // page stays, and the notice offers the address in the container.
        BMessage notice(kWindowNotice);
        notice.AddString("text", ("This site opens in the container “" + info->name
            + "”, but a form was sent from here, so it stayed in this tab.").c_str());
        BMessage open(kNewTab);
        open.AddString("url", url.c_str());
        open.AddUInt32("container", container);
        notice.AddString("button", ("Open in " + info->name).c_str());
        notice.AddMessage("reply", &open);
        PostMessage(&notice);
        // The notice is the window's, not the tab's: it goes by itself
        // after a while, unless another one replaced it.
        BMessage dismiss(kDismissWindowNotice);
        dismiss.AddString("if_text", notice.GetString("text", ""));
        BMessageRunner::StartSending(BMessenger(this), &dismiss, 30000000, 1);
        return;
    }
    // The tab the navigation was in closes when it showed nothing yet (a
    // new tab, a link from another application).
    const bool blank = source && !source->back && !source->forward
        && (source->loadSuccessSequence == 0 || source->url.empty() || source->url == url || source->url == "about:blank"
            || source->url == NewTabAddress() || source->url == HomeAddress());
    int32 index = -1;
    if (source)
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == source->id) index = int32(i) + 1;
    const int64 sourceID = source ? source->id : 0;
    const int64 group = source && !source->pinned ? source->group : 0;
    const bool select = !source || sourceID == fSelected;
    const int64 created = fNextID;
    CreateTab(url, select, nullptr, index, 0, 0, 0, container);
    auto* opened = FindTabByID(created);
    if (!opened) {
        source = sourceID ? FindTabByID(sourceID) : nullptr;
        loadHere();
        return;
    }
    // Its loads stay in it until the user navigates in it, so rules that
    // send sites back and forth move a navigation once.
    Containers::Shared().MarkRouted(opened->messenger);
    if (group) opened->group = group;
    if (blank && sourceID && FindTabByID(sourceID)) CloseTab(sourceID);
    // Otherwise the address field shows the tab's own page again.
    else RefreshChrome();
}

} // namespace summit
#endif
