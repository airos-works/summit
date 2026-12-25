#pragma once
// File › Import from Another Browser… (#726): the profiles found on this
// device, what to bring from the one chosen, and what came of it
// (core/BrowserImport.h). Nothing is read before Import is pressed. Its last
// row takes Arc's sidebar from a file that the user chooses
// (core/SidebarImport.h, #1039), says what is in it and can undo it.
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

// Tabs of an imported sidebar (#1039), to the application, which hands it to
// the ordinary window used last, or opens one: they wait there unloaded.
// Repeated "url", "title" and "space", int64 "import". The same without
// "url" takes back those of an import that were not used since.
// The import window is "done": it gets kImportedTabsDone (its "import") from
// each window that is through, and before those, when tabs are taken back,
// one from the application with the number of "windows" that it asks.
constexpr uint32 kImportedTabs = 'opit';
constexpr uint32 kImportedTabsDone = 'opid';
// To the application: replies with that window as "window", which it opens
// first ("opened") when there is none and "open" says so; to the window: replies with
// the space it shows as "space" and how many tabs it still takes as "room".
constexpr uint32 kImportPlace = 'impl';

// withStore runs a function with a page of the ordinary cookie store (no
// private or Tor window, no container); false when none is open. Any thread.
using WithOrdinaryStore = std::function<bool(const std::function<void(BWebKitView&)>&)>;

// One window for the application, brought forward when it is open.
void ShowBrowserImportWindow(std::shared_ptr<SharedProfile> shared, BRect owner, WithOrdinaryStore withStore);
}
