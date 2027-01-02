// Open tabs of the other devices and Send to Device (#725). The rules and
// what a front end does are in core/SyncTabs.h.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "NoticeBar.h"
#include "SharedProfile.h"
#include "core/CloudSync.h"
#include <Menu.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <SeparatorItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <ctime>

namespace summit {
namespace {
constexpr int32 kTabsPerDevice = 25;

std::string Short(const std::string& text, size_t limit = 60)
{
    BString label(text.c_str());
    if (label.CountChars() > int32(limit)) {
        label.TruncateChars(int32(limit) - 1);
        label << B_UTF8_ELLIPSIS;
    }
    return label.String();
}

std::string Ago(int64_t then)
{
    const int64_t minutes = std::max<int64_t>(0, std::time(nullptr) - then) / 60;
    auto count = [](int64_t n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? "" : "s") + " ago"; };
    if (minutes < 2) return "just now";
    if (minutes < 60) return count(minutes, "minute");
    if (minutes < 48 * 60) return count(minutes / 60, "hour");
    return count(minutes / (24 * 60), "day");
}

const char* PlatformName(const std::string& platform)
{
    return platform == "airos" ? "air/OS" : platform == "haiku" ? "Haiku" : platform == "linux" ? "Linux"
        : platform == "windows" ? "Windows" : platform == "android" ? "Android" : "";
}

std::string DeviceLabel(const sync::DeviceTabs& device)
{
    const std::string platform = PlatformName(device.platform);
    return Short(device.name, 40) + (platform.empty() ? "" : " (" + platform + ")");
}
}

bool BrowserWindow::SyncsTabs() const
{
    if (fPrivate || fTor || !fShared || !fShared->Sync()) return false;
    const auto status = fShared->Sync()->GetStatus();
    return status.connected && !status.locked && (status.categories & sync::Tabs);
}

std::string BrowserWindow::SyncTabsKey() const
{
    if (!SyncsTabs()) return fShared && fShared->Sync() && fShared->Sync()->GetStatus().locked ? "locked" : "off";
    std::string key;
    for (const auto& device : fShared->Sync()->Devices())
        key += device.id + device.name + std::to_string(device.updated) + '/' + std::to_string(device.tabs.size()) + ';';
    // "5 minutes ago" goes on.
    return key + std::to_string(std::time(nullptr) / 60);
}

void BrowserWindow::FillDeviceTabsMenu(BMenu* target)
{
    if (!target) return;
    while (target->CountItems() > 0) delete target->RemoveItem(int32(0));
    auto note = [target](const char* text) {
        auto* item = new BMenuItem(text, nullptr);
        item->SetEnabled(false);
        target->AddItem(item);
    };
    if (fPrivate || fTor) note("Not in private windows");
    else if (!SyncsTabs()) {
        auto* open = new BMessage(kShowPreferences);
        open->AddString("tab", "sync");
        // Locked, also while a start still unlocks it: what is on is not known.
        const auto status = fShared && fShared->Sync() ? fShared->Sync()->GetStatus() : sync::Status{};
        auto* item = new BMenuItem(status.connected && status.locked ? "Unlock sync…" : "Turn on open tabs in sync…", open);
        item->SetTarget(this);
        target->AddItem(item);
    } else {
        const auto devices = fShared->Sync()->Devices();
        if (devices.empty()) note("No other device has synced its tabs yet");
        for (const auto& device : devices) {
            auto* menu = new BMenu(DeviceLabel(device).c_str());
            auto* updated = new BMenuItem(("Updated " + Ago(device.updated)).c_str(), nullptr);
            updated->SetEnabled(false);
            menu->AddItem(updated);
            menu->AddSeparatorItem();
            int32 shown = 0;
            for (const auto& tab : device.tabs) {
                if (shown++ == kTabsPerDevice) break;
                auto* message = new BMessage(kSyncTabsCommand);
                message->AddString("action", "open");
                message->AddString("url", tab.url.c_str());
                auto* item = new BMenuItem(Short(tab.title.empty() ? tab.url : tab.title).c_str(), message);
                menu->AddItem(item);
            }
            if (device.tabs.empty()) {
                auto* none = new BMenuItem("No open web pages", nullptr);
                none->SetEnabled(false);
                menu->AddItem(none);
            } else if (int32(device.tabs.size()) > kTabsPerDevice) {
                auto* rest = new BMenuItem((std::to_string(device.tabs.size() - kTabsPerDevice) + " more, not shown").c_str(), nullptr);
                rest->SetEnabled(false);
                menu->AddItem(rest);
            }
            menu->AddSeparatorItem();
            auto* forget = new BMessage(kSyncTabsCommand);
            forget->AddString("action", "forget");
            forget->AddString("device", device.id.c_str());
            menu->AddItem(new BMenuItem("Remove from list", forget));
            menu->SetTargetForItems(this);
            target->AddItem(menu);
        }
    }
}

// From the address field: the same menu, under it.
void BrowserWindow::ShowDeviceTabs()
{
    auto* menu = new BPopUpMenu("Tabs from other devices", false, false);
    FillDeviceTabsMenu(menu);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(fAddress->ConvertToScreen(fAddress->Bounds().LeftBottom()), true, true, true);
}

BMenu* BrowserWindow::SendToDeviceMenu(const char* label, const std::string& url, const std::string& title)
{
    if (!SyncsTabs()) return nullptr;
    auto* menu = new BMenu(label);
    for (const auto& device : fShared->Sync()->Devices()) {
        auto* message = new BMessage(kSyncTabsCommand);
        message->AddString("action", "send");
        message->AddString("device", device.id.c_str());
        message->AddString("name", device.name.c_str());
        message->AddString("url", url.c_str());
        message->AddString("title", title.c_str());
        menu->AddItem(new BMenuItem(DeviceLabel(device).c_str(), message));
    }
    if (!menu->CountItems()) {
        auto* none = new BMenuItem("No other device yet", nullptr);
        none->SetEnabled(false);
        menu->AddItem(none);
    }
    menu->SetTargetForItems(this);
    menu->SetEnabled(sync::CanSendTab(url));
    return menu;
}

void BrowserWindow::FillSendPageMenu()
{
    if (!fSendPageMenu) return;
    while (fSendPageMenu->CountItems() > 0) delete fSendPageMenu->RemoveItem(int32(0));
    auto* tab = ActiveTab();
    std::unique_ptr<BMenu> fresh(tab && !Unrecorded(*tab) ? SendToDeviceMenu("", tab->url, tab->title) : nullptr);
    if (fresh)
        while (fresh->CountItems() > 0) fSendPageMenu->AddItem(fresh->RemoveItem(int32(0)));
    fSendPageMenu->SetTargetForItems(this);
    fSendPageMenu->SetEnabled(fresh && fresh->IsEnabled());
}

void BrowserWindow::SyncTabsCommand(const BMessage& message)
{
    const std::string action = message.GetString("action", "");
    const std::string url = message.GetString("url", "");
    if (action == "open") {
        // An ordinary tab, in no container whatever the page in front is in.
        if (sync::CanSendTab(url)) CreateTab(url, true, nullptr, NewTabIndex());
    } else if (action == "arrived") {
        // From the application, maybe more than once until this has run. The
        // tab is this window's if it still waits in the profile: another may
        // have opened it, or its site was forgotten. The save that drops it
        // there may wait for SaveSession(), which holds the open tab.
        bool mine = false;
        fShared->Change([&](Profile& profile) -> uint32 {
            mine = profile.SentTabOpened(message.GetString("id", ""));
            return mine ? SharedProfile::kSettingsChanged : 0;
        }, BMessenger(), false);
        if (!mine || !sync::CanSendTab(url)) return;
        int64 before = fNextID;
        // One that waited for a window may be open: its notification's click.
        const auto open = std::find_if(fTabs.begin(), fTabs.end(), [&](const auto& tab) { return tab.url == url && !tab.container && !tab.offTheRecord; });
        if (message.GetBool("waited", false) && open != fTabs.end()) before = open->id;
        else CreateTab(url, false, nullptr, -1);
        const std::string from = message.GetString("from", "");
        const std::string title = message.GetString("title", "");
        fSentTabNotice = "Tab from " + (from.empty() ? std::string("another device") : Short(from, 40)) + ": "
            + Short(title.empty() ? url : title, 80);
        fSentTab = fNextID != before && FindTabByID(before) ? before : 0;
        SaveSession();
        RefreshNoticeBar();
    } else if (action == "show" || action == "dismiss") {
        const int64 id = fSentTab;
        fSentTabNotice.clear();
        fSentTab = 0;
        RefreshNoticeBar();
        if (action == "show" && FindTabByID(id)) SelectTab(id);
    } else if (!SyncsTabs()) {
        fStatus->SetText("Open tabs are not synced, or sync is locked.");
    } else if (action == "devices") {
        ShowMobileDevices(message.GetString("device", ""));
    } else if (action == "send") {
        const auto problem = fShared->Sync()->SendTab(message.GetString("device", ""), url, message.GetString("title", ""));
        const std::string said = problem.empty() ? "Sent to " + std::string(message.GetString("name", "the device")) + "." : problem;
        // As a notice of the tab: leaving the link must not wipe it.
        if (auto* tab = FindTabByID(SelectedTabID())) {
            tab->notice = said;
            tab->noticeUntil = system_time() + 6000000;
        }
        fStatus->SetText(said.c_str());
        MobileToast(said.c_str());
    } else if (action == "forget") {
        fShared->Sync()->ForgetDevice(message.GetString("device", ""));
        fDynamicMenusKey.clear();
    }
}

bool BrowserWindow::SentTabNotice()
{
    if (fSentTabNotice.empty()) return false;
    auto button = [](const char* action) {
        auto* message = new BMessage(kSyncTabsCommand);
        message->AddString("action", action);
        return message;
    };
    fNoticeBar->SetNotice(fSentTabNotice, {{"Show tab", button("show")}, {"OK", button("dismiss")}});
    return true;
}
}
#endif
