// Pages for tabs that have none, so that extensions know them (#1312): one is
// never loaded and has no process. The tab takes it when it loads, and keeps
// its id for the extensions. docs/extensions.md, "Windows".
#include "Browser.h"
#include "Containers.h"
#include "Extensions.h"
#include "ExtensionsWin.h"

namespace summit::win {

void Tab::makePlaceholder()
{
    if (page || placeholder.page || unrecorded() || window.closing || !window.app.extensions) return;
    // A page of its container: extensions ask for its cookies by it.
    if (container && !(window.app.containers && window.app.containers->store(container))) return;
    window.app.extensions->prepare({});
    const auto config = window.app.configuration(false, false, nullptr, container);
    placeholder.view = adopt(WKViewCreate(RECT {}, config.get(), window.hwnd));
    placeholder.child = WKViewGetWindow(placeholder.view.get());
    placeholder.page = WKViewGetPage(placeholder.view.get());
    WKViewSetIsInWindow(placeholder.view.get(), false);
    ShowWindow(placeholder.child, SW_HIDE);
}

void Tab::dropPlaceholder()
{
    toldUnloaded.clear();
    if (!placeholder.page) return;
    auto gone = std::exchange(placeholder, {});
    // As Tab::release: the window goes while its view is there.
    if (IsWindow(gone.child)) DestroyWindow(gone.child);
    else WKPageClose(gone.page);
}

bool Tab::takePlaceholder()
{
    if (!placeholder.page) return false;
    auto taken = std::exchange(placeholder, {});
    view = std::move(taken.view);
    child = taken.child;
    page = taken.page;
    return true;
}

uint64_t Tab::extensionID() const
{
    const auto known = page ? page : placeholder.page;
    return known && !unrecorded() ? WKSummitExtensionsPageIdentifier(known) : 0;
}

} // namespace summit::win
