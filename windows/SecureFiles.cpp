#include "Downloads.h"
#include "OffTheRecord.h"
#include "MainThread.h"
#include "Menu.h"
#include <WebKit/WKURL.h>

// Downloads of private and Tor windows. Files of Tor windows, and with
// HTTPS-Only those of the others, come over https first, as their pages do
// (#343). The rule is SecureFile's (src/core/HttpsOnly.h).
namespace summit::win {
using State = DownloadStatus::State;

bool DownloadList::torOpen() const
{
    return fApp.torReady() && std::ranges::any_of(fApp.windows, [](auto& window) { return window->tor && !window->closing; });
}

bool DownloadList::windowOpen(bool isTor) const
{
    if (!isTor && !fApp.openVisits().empty()) return true;
    return std::ranges::any_of(fApp.windows, [isTor](auto& window) { return window->privateMode && window->tor == isTor && !window->closing; });
}

bool DownloadList::runsInTor() const
{
    // Also one whose place is still asked for.
    return std::ranges::any_of(fItems, [](auto& item) { return item->isTor && item->active(); })
        || std::ranges::any_of(fAsking, [](auto& each) { return each.second.isTor; });
}

void DownloadList::windowClosed()
{
    for (auto& item : fItems)
        if (item->isPrivate && (item->visit ? item->visit->expired() : !windowOpen(item->isTor))) item->leaves = true;
    dropEnded();
}

void DownloadList::dropEnded()
{
    if (fQuitting) return;
    if (std::erase_if(fItems, [](auto& item) { return item->leaves && !item->active(); })) {
        // The button stays red for a row that is still there.
        if (std::ranges::none_of(fItems, [](auto& item) { return item->record.state == State::Failed; })) fFailed = false;
        changed();
    }
    if (fApp.tor && fApp.tor->running() && !windowOpen(true) && !runsInTor()) fApp.tor->stop();
}

bool DownloadList::startSecure(std::shared_ptr<SecureFile> file)
{
    const bool isTor = file->From() == BrowsingKind::Tor, isPrivate = file->From() != BrowsingKind::Ordinary;
    if (isTor && !torOpen()) return false;
    auto url = adopt(WKURLCreateWithUTF8CString(file->Start(fApp.httpsOnly).c_str()));
    auto download = adopt(WKSummitStartDownload(fApp.context.get(), fApp.dataStore(isPrivate, isTor), url.get()));
    if (!download) return false;
    track(download.get(), isPrivate, isTor, std::move(file));
    WKRetain(download.get());
    fAsking[download.get()].handle.reset(download.get());
    return true;
}

// It ended without https: over a redirect to an http address, or before the
// server answered. The list says so, and a question follows.
bool DownloadList::stoppedInsecure(WKDownloadRef key, bool redirected)
{
    const auto asked = fAsking.find(key);
    auto* item = find(key);
    const auto file = asked != fAsking.end() ? asked->second.secure : item ? item->secure : nullptr;
    if (fQuitting || !file) return false;
    // Once it has a place it had an answer.
    if (!redirected && file->Failed(item && !item->partial.empty()) != SecureFile::Next::Ask) return false;
    if (!item) {
        auto made = std::make_unique<Item>();
        made->id = fNext++;
        made->isPrivate = asked->second.isPrivate;
        made->isTor = asked->second.isTor;
        made->secure = file;
        made->record.url = made->record.requestURL = file->URL();
        auto name = file->URL().substr(0, file->URL().find_first_of("?#"));
        name = name.substr(name.rfind('/') + 1);
        made->record.filename = DisplayText(name.empty() ? file->AskedHost() : name, 200);
        item = made.get();
        fItems.insert(fItems.begin(), std::move(made));
    }
    WKRetain(key);
    const auto held = adopt(key);
    fAsking.erase(key);
    WKDownloadClientV0 empty {};
    WKDownloadSetClient(key, &empty.base);
    fail(*item, "No secure connection to " + file->AskedHost());
    // Not inside the engine's call: the question runs a loop of its own.
    onMain([&app = fApp, id = item->id] { if (app.downloads) app.downloads->askInsecure(id); });
    return true;
}

// In a window of its kind. Without one it stays in the list; Try Again asks
// again.
void DownloadList::askInsecure(uint64_t id)
{
    auto* item = find(id);
    if (!item || item->active() || !item->secure || (item->isTor && !torOpen())) return;
    Window* owner = nullptr;
    for (auto& window : fApp.windows)
        if (window->kind() == item->secure->From() && !window->closing && (!owner || GetActiveWindow() == window->hwnd)) owner = window.get();
    if (!owner) return;
    const auto file = item->secure;
    auto& app = fApp;
    if (!askQuestion(owner->hwnd, wide(file->Title()), wide(file->Text()), L"Download", nullptr, nullptr, nullptr, true) || !app.downloads || fQuitting) return;
    item = find(id);
    if (!item || item->secure != file) return;
    file->Allow();
    begin(id);
}
}
