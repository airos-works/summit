#include "Containers.h"
#include "Downloads.h"
#include "OffTheRecord.h"
#include "MainThread.h"
#include <WebKit/WKErrorRef.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>

// Downloads that stop and go on (#955): paused, after a connection was lost,
// or after Summit ended. What has come stays in a file beside the target, and
// the engine asks the server for the rest of it, which it sends only while the
// file there is the same one (its ETag or date); else it all comes again.
namespace summit::win {
using State = DownloadStatus::State;

namespace {
uint64_t sizeOf(const fs::path& file)
{
    std::error_code bad;
    const auto size = file.empty() ? 0 : fs::file_size(file, bad);
    return bad ? 0 : size;
}
}

DownloadList::Item::~Item()
{
    if (!partial.empty()) DeleteFileW(partial.c_str());
}

size_t DownloadList::lostByQuitting() const
{
    const bool all = fApp.profile.clearOnQuit.contains("downloads");
    return size_t(std::ranges::count_if(fItems, [all](auto& item) { return item->active() && (all || item->isPrivate || !item->record.acceptsRanges); }));
}

void DownloadList::dropPartial(Item& item)
{
    if (!item.partial.empty()) DeleteFileW(item.partial.c_str());
    item.partial.clear();
    item.held.reset();
    item.base = 0;
    item.record.partial = false;
    item.record.partialFile.clear();
}

// "name.ext.download", which the next start does not take for a leftover. One
// of a private window keeps its name that says nothing, and goes with Summit.
void DownloadList::keepPartial(Item& item)
{
    const auto guid = item.partial.stem().wstring();
    if (item.isPrivate || guid.size() != 38 || guid.front() != L'{') return;
    const auto place = freePlace(item.partial.parent_path(), item.target().filename().wstring() + L".download", nullptr);
    if (MoveFileExW(item.partial.c_str(), place.c_str(), 0)) {
        item.partial = place;
        item.record.partialFile = utf8(place.filename().wstring());
        item.held.reset();
    } else if (!item.held) item.held.reset(CreateMutexW(nullptr, FALSE, heldName(guid).c_str()));
}

void DownloadList::restore(Item& item)
{
    auto& record = item.record;
    if (record.partial && record.acceptsRanges && !record.partialFile.empty()) {
        const auto file = item.target().parent_path() / wide(record.partialFile);
        if (const auto size = sizeOf(file)) {
            item.partial = file;
            record.received = size;
            keepPartial(item);
            return;
        }
    }
    record.partial = false;
    record.partialFile.clear();
    if (record.state != State::Paused || !record.interrupted) return;
    record.state = State::Failed;
    if (record.error.empty()) record.error = "Summit stopped while it downloaded";
}

void DownloadList::pause(uint64_t id)
{
    auto* item = find(id);
    if (!item || !item->active() || !item->handle) return;
    auto handle = std::move(item->handle);
    item->record.state = State::Paused;
    item->rate = 0;
    item->closing = true;
    WKDownloadClientV0 empty {};
    WKDownloadSetClient(handle.get(), &empty.base);
    // The network process has the file open until it answers.
    struct Stopped { uint64_t id; fs::path file; };
    WKDownloadCancel(handle.get(), new Stopped { id, item->partial }, [](WKDataRef, const void* context) {
        std::unique_ptr<const Stopped> stopped(static_cast<const Stopped*>(context));
        if (shared) shared->engineClosed(stopped->id, stopped->file);
    });
    changed();
    for (auto& window : fApp.windows)
        if (GetActiveWindow() == window->hwnd) window->announce(L"Paused " + wide(item->record.filename));
}

void DownloadList::engineClosed(uint64_t id, const fs::path& file)
{
    auto* item = find(id);
    if (!item || !item->closing) {
        // Off the list meanwhile.
        if (!file.empty()) DeleteFileW(file.c_str());
        return;
    }
    item->closing = false;
    const auto size = sizeOf(item->partial);
    if (item->paused() && item->record.acceptsRanges && size) {
        // All of them, also those that no message told of.
        item->record.received = size;
        keepPartial(*item);
    } else dropPartial(*item);
    changed();
}

void DownloadList::afresh(Item& item)
{
    item.handle.reset();
    item.rate = 0;
    dropPartial(item);
    item.record.state = State::Failed;
    // Not inside the engine's call.
    onMain([&app = fApp, id = item.id] { if (app.downloads) app.downloads->begin(id); });
}

// Its connection may come back: it goes on by itself then, after a wait that
// grows with each try that brings nothing. Other failures wait for a person.
void DownloadList::lost(Item& item, WKErrorRef error)
{
    const auto text = error ? utf8(string(adopt(WKErrorCopyLocalizedDescription(error)).get())) : std::string();
    const auto domain = error ? utf8(string(adopt(WKErrorCopyDomain(error)).get())) : std::string();
    const int code = error ? WKErrorGetErrorCode(error) : 0;
    // The engine has closed the file.
    const auto size = item.record.acceptsRanges ? sizeOf(item.partial) : 0;
    if (size && domain == "CurlErrorDomain" && code == 33) { // CURLE_RANGE_ERROR: another part than the one asked for
        afresh(item);
        return;
    }
    if (size) item.record.received = size;
    if (size && !item.leaves && IsConnectionFailure(domain, code)) {
        if (size > item.reached) item.tries = 0;
        item.reached = std::max(item.reached, size);
        if (const double delay = DownloadRetryDelay(item.tries++); delay >= 0) {
            item.retryAt = GetTickCount64() + ULONGLONG(delay * 1000);
            if (!fRetryTimer) fRetryTimer = SetTimer(nullptr, 0, 500, [](HWND, UINT, UINT_PTR, DWORD) { if (shared) shared->reconnect(); });
        }
    }
    fail(item, text, size != 0);
}

void DownloadList::reconnect()
{
    std::vector<uint64_t> due;
    bool more = false;
    const auto now = GetTickCount64();
    for (auto& item : fItems) {
        if (!item->retryAt) continue;
        if (item->retryAt > now) more = true;
        else {
            item->retryAt = 0;
            due.push_back(item->id);
        }
    }
    if (!more && fRetryTimer) KillTimer(nullptr, std::exchange(fRetryTimer, 0));
    if (fQuitting || due.empty()) return;
    for (const auto id : due) begin(id);
    changed();
}

void DownloadList::begin(uint64_t id)
{
    const auto found = std::ranges::find_if(fItems, [&](auto& item) { return item->id == id; });
    if (found == fItems.end() || (*found)->active() || (*found)->closing || (*found)->record.requestURL.empty()) return;
    auto& item = **found;
    // A Tor window's download goes through tor again or not at all.
    if (item.isTor && !torOpen()) return;
    // A visit's has its session, or none.
    const auto visit = item.visit ? item.visit->lock() : nullptr;
    if (item.visit && !visit) return;
    // With the cookies it began with, or not at all.
    if (item.record.container && !(fApp.containers && fApp.containers->store(item.record.container))) {
        item.record.state = State::Failed;
        item.record.error = "Its container is no longer there";
        return changed();
    }
    auto offset = item.record.acceptsRanges ? sizeOf(item.partial) : 0;
    const auto whole = item.record.expected > 0 ? uint64_t(item.record.expected) : 0;
    if (whole && offset > whole) offset = 0;
    if (offset && offset == whole) {
        // Only its name was missing.
        item.saving = true;
    } else {
        const auto url = item.secure ? item.secure->Start(fApp.httpsOnly) : item.record.requestURL;
        const auto store = visit ? visit->store.get() : fApp.dataStore(item.isPrivate, item.isTor, item.record.container);
        auto download = offset ? startDownload(store, url, item.page, offset, item.record.validator) : Owned<WKDownloadRef>();
        if (!download) {
            offset = 0;
            download = startDownload(store, url, item.page);
        }
        if (!download) return;
        track(download.get(), item.isPrivate, item.isTor, item.secure, nullptr, visit, item.page, item.record.container);
        fAsking.erase(download.get());
        item.handle = std::move(download);
    }
    if (!offset) {
        dropPartial(item);
        item.record.expected = -1;
    }
    item.base = offset;
    item.restarted = false;
    item.retryAt = 0;
    item.record.interrupted = false;
    item.record.state = State::Active;
    item.record.error.clear();
    item.record.received = offset;
    item.record.finished = 0;
    std::rotate(fItems.begin(), found, found + 1);
    changed();
    if (item.saving) check();
}
}
