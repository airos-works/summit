#pragma once
// File › Import from Another Browser… (#726): the profiles found on this
// device, what to bring from the one chosen, and what came of it
// (core/BrowserImport.h). Nothing is read before Import is pressed.
#include <Messenger.h>
#include <Rect.h>
#include <functional>
#include <memory>

class BWebKitView;

namespace summit {
class SharedProfile;

// To the application: opens a window with an imported window's tabs, loaded
// when they are first shown. Repeated "url" and "title", bools "pinned",
// int32 "selected".
constexpr uint32 kOpenImportedWindow = 'opiw';

// withStore runs a function with a page of the ordinary cookie store (no
// private or Tor window, no container); false when none is open. Any thread.
using WithOrdinaryStore = std::function<bool(const std::function<void(BWebKitView&)>&)>;

// One window for the application, brought forward when it is open.
void ShowBrowserImportWindow(std::shared_ptr<SharedProfile> shared, BRect owner, WithOrdinaryStore withStore);
}
