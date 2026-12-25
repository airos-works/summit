#pragma once

#include "Browser.h"
#include "Menu.h"
#include "core/SyncTabs.h"

// Open tabs of other devices and Send to Device (#725, core/SyncTabs.h).
// Nothing here happens until Open tabs is on in What to sync.
namespace summit::win {

// What this device lists for the others: the tabs of ordinary windows.
std::vector<sync::SyncedTab> tabsForSync(const Application&);
// Sync is unlocked and Open tabs is on.
bool syncsTabs(const Application&);
void showDeviceTabs(Window&);

// Send to Device, for a page or a link; nothing while there is no device to
// send to, and never in private and Tor windows.
bool canSendToDevice(const Window&, const std::string& url);
void sendMenu(PopupMenu&, Window&, const std::string& label, const std::string& url, const std::string& title);
// The same in the main menu, whose items are numbers from SendToDevice on.
void appendSendMenu(HMENU, Window&);
void sendChosen(Window&, unsigned index);
void sendTab(Window&, const std::string& device, const std::string& url, const std::string& title);

// After each sync: opens what other devices sent, or says that it waits.
void takeSentTabs(Application&);
// Windows' own notification, one at a time; the action is for a click on it.
void showNotification(const wchar_t* title, const std::wstring& text, std::function<void()> action);
void removeNotification();
// Also when an ordinary window has opened. False without one.
bool openSentTabs(Application&, Window* target = nullptr);

} // namespace summit::win
