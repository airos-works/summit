#pragma once
// Open tabs of other devices and Send to Device, in Summit Sync (#725).
// docs/sync.md, "Open tabs".
//
// How a front end uses it. Everything travels in the encrypted vault, only
// while the user has chosen "Open tabs" (sync::Tabs) in What to sync; the
// Sync settings show the switch and "This device's name" by themselves once
// Stores::openTabs is set.
//
//  - Starting the Service: set Stores::openTabs (the tabs of ordinary windows
//    with web pages, unloaded ones too; NEVER a private, Tor or other window
//    that keeps no history), Stores::deviceName (a plain default such as
//    "Linux computer" or the phone's model; the user can change it) and
//    Stores::platform. Extra tabs and other addresses are dropped here.
//  - "Tabs from Other Devices" (a menu, a page or a panel): Service::Devices(),
//    latest first, also after a restart once sync is unlocked. Show name,
//    platform and how long ago `updated` was; a tab opens as a new ordinary
//    tab. ForgetDevice(id) is "Remove from List". Offer all this only if
//    GetStatus().categories has Tabs and the vault is unlocked.
//  - "Send to Device" on a tab, a link or the page: a submenu of Devices().
//    Not in private and Tor windows. SendTab(device, url, title) returns what
//    is wrong as plain text, "" when it is on its way; it wakes the owner so
//    that it goes with a sync now, whatever the timer.
//  - After each Process()/Pulse(), and whenever an ordinary window opens
//    (also the first one after a start, sync locked or not): the tabs sent
//    here are in Profile::sentTabs. For each, open it in the background in an
//    ordinary window, call Profile::SentTabOpened(id), which is true once,
//    and save the profile with that window's session; then say so ("Tab from
//    Laptop" with its title). With no window open they stay there, and a
//    notification, one for each tab, opens them. Keep no copy of your own:
//    Forget This Site and clearing history take them out of the profile.
//
// Tabs are written with other changes, and by themselves at most every ten
// minutes, so browsing does not make the device upload all the time.
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace summit::sync {
inline constexpr size_t kMaxSyncedTabs = 100;
inline constexpr size_t kMaxWaitingTabs = 32;
// Seconds.
inline constexpr int64_t kTabsWriteInterval = 10 * 60;
inline constexpr int64_t kSentTabLifetime = 7 * 24 * 3600;
inline constexpr int64_t kDeviceLifetime = 60 * 24 * 3600;

struct SyncedTab {
    std::string url, title;
    // When it was last looked at, seconds since the epoch; 0 unknown.
    int64_t active = 0;
    bool operator==(const SyncedTab&) const = default;
};
struct DeviceTabs {
    std::string id, name, platform;
    int64_t updated = 0;
    std::vector<SyncedTab> tabs; // latest first
    bool operator==(const DeviceTabs&) const = default;
};
struct SentTab {
    std::string id, to, from; // the devices' ids
    std::string fromName, url, title;
    int64_t sent = 0;
    bool operator==(const SentTab&) const = default;
};

// Web addresses only, the most recent kMaxSyncedTabs of at most 48 KB.
std::vector<SyncedTab> TabsToSync(std::vector<SyncedTab>);
// A tab that may be sent and opened: a web address of usual length.
bool CanSendTab(const std::string& url);
std::string CleanDeviceName(const std::string& name);
// "Linux · 5 minutes ago"
std::string DeviceDetail(const DeviceTabs&, int64_t now);
// "Tab from Laptop: Title", or how many came; not for none.
std::string ArrivalText(const std::vector<SentTab>&);

// For CloudSync and SyncRecords. What this device brings to a merge…
struct TabInput {
    DeviceTabs mine; // no name: nothing to publish
    std::vector<SentTab> outbox;
    std::set<std::string> forget; // devices to take off the list
    std::set<std::string> seen;   // ids of sent tabs that the profile has had
    int64_t now = 0;
};
// …and what it learns.
struct TabOutput {
    std::vector<DeviceTabs> devices;
    std::vector<SentTab> arrived;
    std::set<std::string> placed; // outbox ids now in the vault
};
}
