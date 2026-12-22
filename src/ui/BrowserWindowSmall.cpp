// The small window (#716): one page with its address and no tabs, for a
// quick look or search. Its page moves into a main window's tab as it is.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "FeatureMessages.h"
#include "Messages.h"
#include <Application.h>
#include <Button.h>
#include <Menu.h>
#include <MenuItem.h>
#include <Screen.h>

namespace summit {

BRect SmallWindowFrame()
{
    const BRect screen = BScreen().Frame();
    BRect frame(0, 0, std::min(759.0f, screen.Width() - 40), std::min(619.0f, screen.Height() - 80));
    // A little above the middle, each one beside the last.
    static int32 count = 0;
    const float step = 24 * float(atomic_add(&count, 1) % 6);
    frame.OffsetTo(std::floor((screen.Width() - frame.Width()) / 2) + step, std::floor((screen.Height() - frame.Height()) / 3) + step);
    return frame;
}

void BrowserWindow::OpenSmallWindow(const std::string& url)
{
    BMessage request(kNewWindow);
    if (!url.empty()) request.AddString("url", url.c_str());
    request.AddBool("private", fPrivate);
    request.AddBool("tor", fTor);
    request.AddBool("small", true);
    be_app->PostMessage(&request);
}

void BrowserWindow::SmallWindowCommand()
{
    auto* tab = ActiveTab();
    if (!fSmall) {
        // The start page has nothing to look at: an empty one, to type in.
        const std::string url = tab ? tab->ShownURL() : std::string();
        OpenSmallWindow(url.starts_with("summit:") ? std::string() : url);
        return;
    }
    if (!tab || tab->offTheRecord) return;
    BMessage transfer(kTransferTab);
    transfer.AddMessenger("window", BMessenger(this));
    transfer.AddInt64("id", tab->id);
    transfer.AddBool("private", fPrivate);
    transfer.AddBool("tor", fTor);
    transfer.AddBool("main", true);
    be_app->PostMessage(&transfer);
}

bool BrowserWindow::OpenInMainWindow(const std::string& url, bool background, uint32 container)
{
    if (!fSmall) return false;
    BMessage open(kOpenInMainWindow);
    open.AddString("url", url.c_str());
    open.AddBool("private", fPrivate);
    open.AddBool("tor", fTor);
    open.AddBool("background", background);
    open.AddUInt32("container", container);
    be_app->PostMessage(&open);
    return true;
}

} // namespace summit
#endif
