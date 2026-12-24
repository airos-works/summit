#include "Downloads.h"
#include "DownloadPanel.h"
#include "MainThread.h"
#include "Menu.h"
#include "SiteWarnings.h"
#include "core/LoadError.h"
#include "FileDialogs.h"
#include <shellapi.h>
#include <shlobj.h>
#include <atomic>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <tuple>
#include <WebKit/WKDownloadClient.h>
#include <WebKit/WKErrorRef.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKURLResponse.h>

namespace summit::win {
fs::path downloadsFolder()
{
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &folder);
    fs::path path = folder ? folder : L"";
    CoTaskMemFree(folder);
    return path;
}

// Uses Windows Attachment Services before the finished file gets its name.
// The name supplied to policy includes the final extension.
bool saveFile(const fs::path& partial, const fs::path& target, const std::wstring& source, const std::stop_token& stop)
{
    IAttachmentExecute* attachment = nullptr;
    if (FAILED(CoCreateInstance(CLSID_AttachmentServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&attachment))))
        return false;
    const bool ok = SUCCEEDED(attachment->SetLocalPath(partial.c_str()))
        && SUCCEEDED(attachment->SetFileName(target.filename().c_str()))
        && SUCCEEDED(attachment->SetSource(source.c_str()))
        && SUCCEEDED(attachment->Save());
    attachment->Release();
    return ok && !stop.stop_requested()
        && MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
}

namespace {
constexpr size_t kKept = 100;
using State = DownloadStatus::State;
DownloadList* shared;

// A file that is being downloaded is "{GUID}.download", which says nothing
// about it. When everything stops at once (a power cut, all processes ended)
// nobody removes it; the next start does (#788).
constexpr wchar_t kPartial[] = L".download";

std::wstring heldName(const std::wstring& guid) { return L"Local\\SummitDownload-" + guid; }

void removeLeftovers(const fs::path& folder, const std::stop_token& stop)
{
    WIN32_FIND_DATAW found;
    const auto search = FindFirstFileW((folder / (std::wstring(L"{*}") + kPartial)).c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        const fs::path name = found.cFileName;
        const auto guid = name.stem().wstring();
        GUID id;
        if (name.extension() != kPartial || guid.size() != 38 || FAILED(IIDFromString(guid.c_str(), &id))
            || (found.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) continue;
        if (const auto held = OpenMutexW(SYNCHRONIZE, FALSE, heldName(guid).c_str())) {
            CloseHandle(held);
            continue;
        }
        // Not while anybody has it open: a Summit in another session, or one
        // from before the mutex.
        const auto file = CreateFileW((folder / name).c_str(), DELETE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    } while (!stop.stop_requested() && FindNextFileW(search, &found));
    FindClose(search);
}
}

// Attachment Services can take seconds even after the last byte arrives: one
// file at a time is checked on a thread, which owns a copy of the paths.
struct DownloadList::Check {
    uint64_t id;
    std::atomic<int> result { -1 };
    std::jthread thread;
};

struct DownloadList::Client {
    static WKStringRef destination(WKDownloadRef key, WKURLResponseRef response, WKStringRef suggested, const void*)
    {
        return shared ? shared->destination(key, response, suggested) : nullptr;
    }
    // Asked before anything goes to the next address.
    static bool redirect(WKDownloadRef key, WKURLResponseRef, WKURLRequestRef request, const void*)
    {
        if (!shared) return false;
        const auto asked = shared->fAsking.find(key);
        const auto* item = shared->find(key);
        const auto secure = asked != shared->fAsking.end() ? asked->second.secure : item ? item->secure : nullptr;
        if (!secure || secure->Redirect(shared->fApp.httpsOnly, urlString(adopt(WKURLRequestCopyURL(request)).get()))) return true;
        // Not inside the engine's call.
        WKRetain(key);
        onMain([key] {
            const auto held = adopt(key);
            if (shared && shared->stoppedInsecure(key, true)) WKDownloadCancel(key, nullptr, [](WKDataRef, const void*) { });
        });
        return false;
    }
    static void wrote(WKDownloadRef key, long long, long long total, long long expected, const void*)
    {
        auto* item = shared ? shared->find(key) : nullptr;
        if (!item) return;
        item->record.received = uint64_t(std::max(0ll, total));
        item->record.expected = expected > 0 && expected >= total ? expected : -1;
        const auto now = GetTickCount64();
        if (const auto passed = now - item->sampled; passed >= 1000) {
            const double rate = double(item->record.received - std::min(item->record.received, item->sampledBytes)) * 1000 / double(passed);
            item->rate = item->rate ? (item->rate + rate) / 2 : rate;
            item->sampled = now;
            item->sampledBytes = item->record.received;
        }
        shared->progressed();
    }
    static void finished(WKDownloadRef key, const void*)
    {
        auto* item = shared ? shared->find(key) : nullptr;
        if (!item) return;
        item->handle.reset();
        item->saving = true;
        item->rate = 0;
        shared->check();
        shared->changed();
    }
    static void failed(WKDownloadRef key, WKErrorRef error, WKDataRef, const void*)
    {
        if (!shared || shared->stoppedInsecure(key, false)) return;
        shared->fAsking.erase(key);
        if (auto* item = shared->find(key))
            shared->fail(*item, error ? utf8(string(adopt(WKErrorCopyLocalizedDescription(error)).get())) : std::string());
    }
};

DownloadList::DownloadList(Application& app) : fApp(app), fFile(app.path.parent_path() / L"downloads.json")
{
    shared = this;
    std::ifstream in(fFile, std::ios::binary);
    std::stringstream text;
    if (in) text << in.rdbuf();
    std::set<fs::path> folders { downloadsFolder() };
    for (auto& record : DecodeDownloads(text.str())) {
        if (fItems.size() >= kKept) break;
        auto item = std::make_unique<Item>();
        item->id = fNext++;
        item->record = std::move(record);
        // The engine cannot continue a download of an earlier run.
        if (item->record.state == State::Active || item->record.state == State::Paused) {
            item->record.state = State::Failed;
            if (!item->record.path.empty()) folders.insert(item->target().parent_path());
            if (item->record.error.empty()) item->record.error = "Summit stopped while it downloaded";
        }
        fItems.push_back(std::move(item));
    }
    try {
        fLeftovers = std::jthread([folders = std::move(folders)](std::stop_token stop) {
            for (auto& folder : folders)
                if (!folder.empty() && !stop.stop_requested()) removeLeftovers(folder, stop);
        });
    } catch (const std::system_error&) {
        // The next start tries again.
    }
}

DownloadList::~DownloadList()
{
    if (fCheckTimer) KillTimer(nullptr, fCheckTimer);
    if (fChangeTimer) KillTimer(nullptr, fChangeTimer);
    fCheck.reset(); // stops and joins its thread
    for (auto& item : fItems)
        if (!item->partial.empty()) DeleteFileW(item->partial.c_str());
    if (fTaskbar) fTaskbar->Release();
    shared = nullptr;
}

DownloadList::Item* DownloadList::find(uint64_t id) const
{
    for (auto& item : fItems) if (item->id == id) return item.get();
    return nullptr;
}

DownloadList::Item* DownloadList::find(WKDownloadRef key) const
{
    for (auto& item : fItems) if (item->handle.get() == key) return item.get();
    return nullptr;
}

size_t DownloadList::running() const
{
    return size_t(std::ranges::count_if(fItems, [](auto& item) { return item->active(); }));
}

std::optional<double> DownloadList::progress() const
{
    uint64_t received = 0, expected = 0;
    bool any = false;
    for (auto& item : fItems) {
        if (!item->active()) continue;
        any = true;
        if (item->saving) continue;
        if (item->record.expected <= 0) return -1;
        received += item->record.received;
        expected += uint64_t(item->record.expected);
    }
    if (!any) return std::nullopt;
    return expected ? std::clamp(double(received) / double(expected), 0., 1.) : 1.;
}

std::wstring DownloadList::statusText(const Item& item) const
{
    if (item.saving) return L"Windows checks the file…";
    DownloadStatus status;
    status.state = item.record.state;
    status.received = item.record.received;
    status.expected = item.record.expected;
    status.rate = item.rate;
    status.host = LoadFailureHost(item.record.url);
    status.error = item.record.error;
    if (item.record.state == State::Succeeded) {
        std::error_code ignored;
        status.missing = !fs::exists(item.target(), ignored);
    }
    return wide(DownloadStatusText(status));
}

void DownloadList::track(WKDownloadRef download, bool isPrivate, bool isTor, std::shared_ptr<SecureFile> secure)
{
    if (!download) return;
    // One that a page or its menu began: it has gone out as it is (over http
    // only where the person let the site's page through), and keeps the rule.
    if (isTor && !secure) secure = std::make_shared<SecureFile>(urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(download)).get())).get()), HttpsOnly::Window::Tor, true);
    fAsking[download] = { isPrivate, isTor, std::move(secure) };
    WKDownloadClientV0 client {};
    client.willPerformHTTPRedirection = Client::redirect;
    client.decideDestinationWithResponse = Client::destination;
    client.didWriteData = Client::wrote;
    client.didFinish = Client::finished;
    client.didFailWithError = Client::failed;
    WKDownloadSetClient(download, &client.base);
}

WKStringRef DownloadList::destination(WKDownloadRef key, WKURLResponseRef response, WKStringRef suggested)
{
    if (fQuitting) return nullptr;
    auto* item = find(key);
    std::error_code ignored;
    // From an address that is known for malware or deception (#901).
    if (const auto source = urlString(adopt(WKURLResponseCopyURL(response)).get()); fApp.siteWarnings->Check(source) != safebrowsing::Threat::None) {
        if (item) fail(*item, "Summit stopped it: the address is on a list of dangerous sites");
        fAsking.erase(key);
        for (auto& window : fApp.windows)
            if (GetActiveWindow() == window->hwnd) window->showToast(L"Summit stopped a download from a dangerous site.");
        return nullptr;
    }
    // One made again goes where it would have gone, unless a file is there now.
    fs::path target = item ? item->target() : fs::path();
    // One that ended without https never had a place.
    const bool placed = item && !item->record.path.empty();
    if (!placed || fs::exists(target, ignored)) {
        const auto asked = fAsking.extract(key);
        if (!item && asked.empty()) return nullptr;
        const auto id = item ? item->id : 0;
        std::wstring name = placed ? target.filename().wstring() : string(suggested).substr(0, 200);
        for (auto& c : name)
            if (c < 32 || wcschr(L"\\/:*?\"<>|", c) || (c >= 0x202a && c <= 0x202e)
                || (c >= 0x2066 && c <= 0x2069)) c = L'_';
        if (name.empty() || name == L"." || name == L"..") name = L"Download";
        name.resize(32768);
        const auto folder = placed ? target.parent_path() : downloadsFolder();
        OPENFILENAMEW panel { sizeof(panel) };
        panel.hwndOwner = GetActiveWindow();
        panel.lpstrInitialDir = folder.c_str();
        panel.lpstrFile = name.data();
        panel.nMaxFile = static_cast<DWORD>(name.size());
        panel.lpstrFilter = L"All files\0*.*\0";
        panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
        // Other downloads go on, and the last window can close, behind it.
        WKRetain(key);
        const auto held = adopt(key);
        const bool ownLists = item ? item->isPrivate || item->isTor : asked.mapped().isPrivate || asked.mapped().isTor;
        const auto chosen = chooseFiles(panel, Choose::Save, ownLists);
        if (!shared || fQuitting) return nullptr;
        item = id ? find(id) : nullptr;
        if (chosen.empty() || (id && !item)) {
            if (item) {
                item->handle.reset();
                item->record.state = State::Cancelled;
                changed();
            }
            return nullptr;
        }
        target = chosen.front();
        if (!item) {
            auto made = std::make_unique<Item>();
            made->id = fNext++;
            made->isPrivate = asked.mapped().isPrivate;
            made->isTor = asked.mapped().isTor;
            made->leaves = made->isPrivate && !windowOpen(made->isTor);
            made->secure = asked.mapped().secure;
            WKRetain(key);
            made->handle.reset(key);
            item = made.get();
            fItems.insert(fItems.begin(), std::move(made));
            while (fItems.size() > kKept && !fItems.back()->active()) fItems.pop_back();
            item->record.requestURL = urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(key)).get())).get());
        }
    }
    item->record.url = urlString(adopt(WKURLResponseCopyURL(response)).get());
    item->record.path = utf8(target.wstring());
    item->record.filename = utf8(target.filename().wstring());
    GUID id {};
    wchar_t unique[40] {};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, unique, std::size(unique))) {
        fail(*item, "Summit could not create the file");
        return nullptr;
    }
    item->held.reset(CreateMutexW(nullptr, FALSE, heldName(unique).c_str()));
    item->partial = target.parent_path() / (std::wstring(unique) + kPartial);
    started(*item);
    return wkString(item->partial.wstring()).release();
}

void DownloadList::started(Item& item)
{
    item.record.started = int64_t(std::time(nullptr));
    item.sampled = GetTickCount64();
    item.sampledBytes = 0;
    changed();
    // The window in use shows the list for a moment.
    for (auto& window : fApp.windows)
        if (!window->closing && GetActiveWindow() == window->hwnd) {
            window->downloadStarted();
            window->announce(L"Downloading " + wide(item.record.filename));
        }
}

void DownloadList::fail(Item& item, const std::string& error)
{
    item.handle.reset();
    item.saving = false;
    item.rate = 0;
    if (!item.partial.empty()) DeleteFileW(item.partial.c_str());
    item.partial.clear();
    item.record.state = State::Failed;
    item.record.error = error.empty() ? "The download failed" : error;
    item.record.finished = int64_t(std::time(nullptr));
    fFailed = true;
    changed();
    for (auto& window : fApp.windows)
        if (!window->closing && GetActiveWindow() == window->hwnd) {
            window->downloadStarted();
            window->announce(wide(item.record.filename) + L": download failed");
        }
}

void DownloadList::check()
{
    if (fQuitting) return;
    if (fCheck) {
        if (fCheck->result < 0) return;
        const bool saved = fCheck->result > 0;
        auto* item = find(fCheck->id);
        fCheck.reset();
        if (item && !saved) fail(*item, "Windows could not save the file");
        else if (item) {
            item->saving = false;
            item->partial.clear();
            item->record.state = State::Succeeded;
            item->record.finished = int64_t(std::time(nullptr));
            std::error_code ignored;
            if (const auto size = fs::file_size(item->target(), ignored); !ignored) item->record.received = size;
            item->record.expected = int64_t(item->record.received);
            changed();
            // The shell's views of the folder show it at once.
            SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, item->target().c_str(), nullptr);
            for (auto& window : fApp.windows)
                if (GetActiveWindow() == window->hwnd) window->announce(L"Downloaded " + wide(item->record.filename));
        }
    }
    // The oldest first.
    const auto next = std::find_if(fItems.rbegin(), fItems.rend(), [](auto& item) { return item->saving; });
    if (next == fItems.rend()) {
        if (fCheckTimer) KillTimer(nullptr, std::exchange(fCheckTimer, 0));
        return;
    }
    if (!fCheckTimer) fCheckTimer = SetTimer(nullptr, 0, 200, [](HWND, UINT, UINT_PTR, DWORD) { if (shared) shared->check(); });
    fCheck = std::make_unique<Check>();
    fCheck->id = (*next)->id;
    // The file keeps the address it came from, but not one of a private window.
    auto run = [check = fCheck.get(), partial = (*next)->partial, target = (*next)->target(), source = (*next)->isPrivate || (*next)->isTor ? std::wstring(L"about:internet") : wide((*next)->record.url)](std::stop_token stop) {
        bool ok = false;
        if (SUCCEEDED(OleInitialize(nullptr))) {
            ok = saveFile(partial, target, source, stop);
            OleUninitialize();
        }
        check->result = ok;
    };
    try {
        fCheck->thread = std::jthread(run);
    } catch (const std::system_error&) {
        run({}); // the next tick takes the result
    }
}

void DownloadList::cancel(uint64_t id)
{
    auto* item = find(id);
    // Once Windows checks the file it is there.
    if (!item || !item->handle) return;
    auto handle = std::move(item->handle);
    item->record.state = State::Cancelled;
    item->record.finished = int64_t(std::time(nullptr));
    item->rate = 0;
    WKDownloadClientV0 empty {};
    WKDownloadSetClient(handle.get(), &empty.base);
    // The network process has the file open until it answers.
    WKDownloadCancel(handle.get(), new fs::path(std::exchange(item->partial, {})), [](WKDataRef, const void* context) {
        std::unique_ptr<const fs::path> partial(static_cast<const fs::path*>(context));
        DeleteFileW(partial->c_str());
    });
    changed();
}

void DownloadList::retry(uint64_t id)
{
    auto* item = find(id);
    if (!item || item->active()) return;
    // Asks again if there is still no https.
    if (item->secure) item->secure = std::make_shared<SecureFile>(item->secure->URL(), item->secure->From(), true);
    begin(id);
}

bool DownloadList::start(const std::string& url, bool isPrivate)
{
    auto address = adopt(WKURLCreateWithUTF8CString(url.c_str()));
    auto download = adopt(WKSummitStartDownload(fApp.context.get(), fApp.dataStore(isPrivate), address.get()));
    if (!download) return false;
    track(download.get(), isPrivate, false);
    WKRetain(download.get());
    fAsking[download.get()].handle.reset(download.get());
    return true;
}

void DownloadList::begin(uint64_t id)
{
    const auto found = std::ranges::find_if(fItems, [&](auto& item) { return item->id == id; });
    if (found == fItems.end() || (*found)->active() || (*found)->record.requestURL.empty()) return;
    auto& item = **found;
    // A Tor window's download goes through tor again or not at all.
    if (item.isTor && !torOpen()) return;
    auto url = adopt(WKURLCreateWithUTF8CString((item.secure ? item.secure->Start(fApp.httpsOnly) : item.record.requestURL).c_str()));
    auto download = adopt(WKSummitStartDownload(fApp.context.get(), fApp.dataStore(item.isPrivate, item.isTor), url.get()));
    if (!download) return;
    track(download.get(), item.isPrivate, item.isTor, item.secure);
    fAsking.erase(download.get());
    item.handle = std::move(download);
    item.record.state = State::Active;
    item.record.error.clear();
    item.record.received = 0;
    item.record.expected = -1;
    item.record.finished = 0;
    std::rotate(fItems.begin(), found, found + 1);
    changed();
}

void DownloadList::open(uint64_t id, HWND owner)
{
    auto* item = find(id);
    if (!item || item->record.state != State::Succeeded) return;
    const auto target = item->target();
    std::error_code ignored;
    if (!fs::exists(target, ignored)) {
        changed(); // its row says so
        return;
    }
    const auto name = target.filename().wstring();
    if (item->isTor) {
        // It opens in another program, outside Tor (#556).
        if (!askQuestion(owner, L"Open outside Tor?", L"Another program opens this file outside Tor. If the file loads anything from the internet, "
                L"it does so without Tor, which shows sites your real address.", L"Open")) return;
    } else if (RiskyToOpen(item->record.filename)) {
        const auto host = LoadFailureHost(item->record.url);
        if (!askQuestion(owner, L"Open “" + name + L"”?", L"It came from " + (host.empty() ? std::wstring(L"an unknown site") : wide(host))
                + L". Files like this can run programs, install software or open as a local web page. Open it only if you trust where it came from.", L"Open")) return;
    }
    ShellExecuteW(owner, nullptr, target.c_str(), nullptr, target.parent_path().c_str(), SW_SHOWNORMAL);
}

void DownloadList::show(uint64_t id, HWND owner)
{
    const auto* item = find(id);
    const auto target = item ? item->target() : fs::path();
    std::error_code ignored;
    if (item && fs::exists(target, ignored)) {
        PIDLIST_ABSOLUTE list = nullptr;
        if (SUCCEEDED(SHParseDisplayName(target.c_str(), nullptr, &list, 0, nullptr))) {
            const bool shown = SUCCEEDED(SHOpenFolderAndSelectItems(list, 0, nullptr, 0));
            CoTaskMemFree(list);
            if (shown) return;
        }
    }
    auto folder = item && fs::exists(target.parent_path(), ignored) ? target.parent_path() : downloadsFolder();
    ShellExecuteW(owner, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void DownloadList::remove(uint64_t id)
{
    if (std::erase_if(fItems, [&](auto& item) { return item->id == id && !item->active(); })) changed();
}

void DownloadList::clear()
{
    if (std::erase_if(fItems, [](auto& item) { return !item->active(); })) changed();
    fFailed = false;
}

void DownloadList::clearForQuit()
{
    clear();
    for (auto& item : fItems) item->isPrivate = true;
    save();
}

void DownloadList::seen()
{
    if (!std::exchange(fFailed, false)) return;
    for (auto& window : fApp.windows) window->invalidate();
}

// Progress is shown four times a second at most, and not written.
void DownloadList::progressed()
{
    if (!fChangeTimer) fChangeTimer = SetTimer(nullptr, 0, 250, [](HWND, UINT, UINT_PTR, DWORD) { if (shared) shared->notify(); });
}

void DownloadList::changed()
{
    if (fQuitting) return;
    save();
    notify();
    // Not here: callers go on with their item.
    if (std::ranges::any_of(fItems, [](auto& item) { return item->leaves && !item->active(); }))
        onMain([&app = fApp] { if (app.downloads) app.downloads->dropEnded(); });
}

void DownloadList::notify()
{
    if (fChangeTimer) KillTimer(nullptr, std::exchange(fChangeTimer, 0));
    if (fQuitting) return;
    taskbar();
    for (auto& window : fApp.windows)
        if (!window->closing) window->downloadsChanged();
}

void DownloadList::save() const
{
    if (!fApp.writable) return;
    std::vector<DownloadRecord> records;
    for (auto& item : fItems) if (!item->isPrivate) records.push_back(item->record);
    const auto text = EncodeDownloads(records);
    auto temporary = fFile;
    temporary += L".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out.flush()) return;
    }
    MoveFileExW(temporary.c_str(), fFile.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// The meter on Summit's button in the taskbar.
void DownloadList::taskbar()
{
    const auto now = progress();
    if (!fTaskbar) {
        if (!now || FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fTaskbar)))) return;
        if (FAILED(fTaskbar->HrInit())) {
            std::exchange(fTaskbar, nullptr)->Release();
            return;
        }
    }
    for (auto& window : fApp.windows) {
        if (!now) fTaskbar->SetProgressState(window->hwnd, TBPF_NOPROGRESS);
        else if (*now < 0) fTaskbar->SetProgressState(window->hwnd, TBPF_INDETERMINATE);
        else fTaskbar->SetProgressValue(window->hwnd, ULONGLONG(*now * 1000), 1000);
    }
}

void DownloadList::quit()
{
    fQuitting = true;
    if (fCheckTimer) KillTimer(nullptr, std::exchange(fCheckTimer, 0));
    if (fCheck) fCheck->thread.request_stop();
    fCancelling = size_t(std::ranges::count_if(fItems, [](auto& item) { return bool(item->handle); }));
    if (!fCancelling) {
        PostQuitMessage(0);
        return;
    }
    // Keep WebKit's run loop alive until the network process has closed
    // its file handles. Do not wait indefinitely if that process failed.
    const auto timeout = SetTimer(nullptr, 0, 5000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        PostQuitMessage(0);
    });
    for (auto& item : fItems) {
        if (!item->handle) continue;
        WKDownloadClientV0 empty {};
        WKDownloadSetClient(item->handle.get(), &empty.base);
        WKDownloadCancel(item->handle.get(), nullptr, [](WKDataRef, const void*) {
            if (shared && !--shared->fCancelling) PostQuitMessage(0);
        });
    }
    if (!timeout) PostQuitMessage(0);
}
}
