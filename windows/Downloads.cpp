#include "Downloads.h"
#include "Extensions.h"
#include "OffTheRecord.h"
#include "Containers.h"
#include "DownloadPanel.h"
#include "MainThread.h"
#include "Menu.h"
#include "SiteWarnings.h"
#include "Preferences.h"
#include "core/DownloadPlace.h"
#include "core/LoadError.h"
#include "core/PrivacyStats.h"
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

fs::path downloadsPlace(std::string* problem)
{
    auto place = downloads::PlaceFor(Application::shared ? Application::shared->profile.downloadFolder : std::string(), downloadsFolder());
    if (problem) *problem = std::move(place.problem);
    return std::move(place.folder);
}

std::wstring heldName(const std::wstring& guid) { return L"Local\\SummitDownload-" + guid; }

std::wstring safeFileName(std::wstring name)
{
    for (auto& c : name)
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L'_';
    // Windows drops spaces and dots at the end; the name before the first dot
    // must not be a device's.
    const auto trim = [&name] { while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back(); };
    trim();
    name.erase(0, name.find_first_not_of(L' ') == name.npos ? name.size() : name.find_first_not_of(L' '));
    if (name.size() > 180) {
        auto suffix = fs::path(name).extension().wstring();
        if (suffix.size() > 20) suffix.clear();
        name = name.substr(0, 180 - suffix.size()) + suffix;
        trim();
    }
    if (name.empty()) return L"Download";
    auto device = name.substr(0, name.find(L'.'));
    while (!device.empty() && device.back() == L' ') device.pop_back();
    for (const auto* reserved : { L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$" })
        if (!_wcsicmp(device.c_str(), reserved)) return L"_" + name;
    if (device.size() == 4 && (!_wcsnicmp(device.c_str(), L"COM", 3) || !_wcsnicmp(device.c_str(), L"LPT", 3))
        && (iswdigit(device[3]) || device[3] == 0xb9 || device[3] == 0xb2 || device[3] == 0xb3)) return L"_" + name;
    // Explorer reads these as soon as their folder is shown, and may contact a server they name.
    const auto suffix = fs::path(name).extension().wstring();
    for (const auto* read : { L".lnk", L".url", L".scf", L".local", L".library-ms", L".searchconnector-ms", L".search-ms", L".pif" })
        if (!_wcsicmp(suffix.c_str(), read)) return name + L".download";
    if (!_wcsicmp(name.c_str(), L"desktop.ini")) return name + L".download";
    return name;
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

// A file that is being downloaded is "{GUID}.download", which says nothing
// about it. When everything stops at once (a power cut, all processes ended)
// nobody removes it; the next start does (#788).
constexpr wchar_t kPartial[] = L".download";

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
        item->record.received = item->base + uint64_t(std::max(0ll, total));
        if (expected > 0 && expected >= total) item->record.expected = int64_t(item->base) + expected;
        else if (!item->base) item->record.expected = -1;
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
        auto* item = shared->find(key);
        // Before the server answered: the list has to say so, nothing else does.
        if (!item && !shared->fQuitting && shared->fAsking.contains(key))
            item = shared->listWithoutAnswer(key, urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(key)).get())).get()));
        // Its handle can be the last one, inside the engine's call.
        WKRetain(key);
        const auto held = adopt(key);
        shared->fAsking.erase(key);
        if (item) shared->lost(*item, error);
    }
};

DownloadList* DownloadList::shared = nullptr;

DownloadList::DownloadList(Application& app) : fApp(app), fFile(app.path.parent_path() / L"downloads.json")
{
    shared = this;
    std::ifstream in(fFile, std::ios::binary);
    std::stringstream text;
    if (in) text << in.rdbuf();
    std::set<fs::path> folders { downloadsFolder(), downloads::PlaceFor(fApp.profile.downloadFolder, downloadsFolder()).folder };
    for (auto& record : DecodeDownloads(text.str())) {
        if (fItems.size() >= kKept) break;
        auto item = std::make_unique<Item>();
        item->id = fNext++;
        item->record = std::move(record);
        if (item->pending() && !item->record.path.empty()) folders.insert(item->target().parent_path());
        restore(*item);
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
    if (fRetryTimer) KillTimer(nullptr, fRetryTimer);
    fCheck.reset(); // stops and joins its thread
    // The next start goes on with these; what others hold is removed.
    for (auto& item : fItems)
        if (item->record.partial && item->record.acceptsRanges && !item->isPrivate) item->partial.clear();
    fItems.clear();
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
    status.interrupted = item.record.interrupted;
    status.resumable = item.canGoOn();
    status.restarted = item.restarted;
    status.reconnecting = item.retryAt != 0;
    if (item.record.state == State::Succeeded) {
        std::error_code ignored;
        status.missing = !fs::exists(item.target(), ignored);
    }
    return wide(DownloadStatusText(status));
}

void DownloadList::track(WKDownloadRef download, bool isPrivate, bool isTor, std::shared_ptr<SecureFile> secure, Tab* from, std::shared_ptr<OffTheRecordVisit> visit, const std::string& page, uint32_t container)
{
    if (!download) return;
    // One that a page or its menu began: it has gone out as it is (over http
    // only where the person let the site's page through), and keeps the rule.
    if (!secure) {
        const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(download)).get())).get());
        if (isTor || fApp.siteHttpsOnly(url)) secure = std::make_shared<SecureFile>(url, BrowsingKindOf(isPrivate, isTor), true);
    }
    auto& asking = fAsking[download];
    asking = { isPrivate, isTor, std::move(secure) };
    if (from) visit = from->offTheRecord;
    if (visit) asking.visit = visit;
    asking.page = from ? from->record.url : page;
    asking.container = from ? from->container : container;
    if (from) {
        asking.tab = from->id;
        const auto last = std::exchange(from->downloadInput, from->window.lastInput);
        if (last == from->window.lastInput) {
            auto site = RegistrableDomain(from->record.url);
            if (site.empty()) site = AddressHost(from->record.url);
            asking.site = std::move(site);
            asking.owner = from->window.hwnd;
        }
    }
    WKDownloadClientV0 client {};
    client.willPerformHTTPRedirection = Client::redirect;
    client.decideDestinationWithResponse = Client::destination;
    client.didWriteData = Client::wrote;
    client.didFinish = Client::finished;
    client.didFailWithError = Client::failed;
    WKDownloadSetClient(download, &client.base);
}

// Keep the extension's actual request and let the ordinary Windows client
// handle redirects, safe filenames, partial files and Attachment Services.
uint64_t DownloadList::fromExtension(WKDownloadRef download, WKStringRef filename, bool saveAs, uint32_t container)
{
    if (fQuitting || !download) return 0;
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(download)).get())).get());
    track(download, false, false, nullptr, nullptr, nullptr, {}, container);
    auto* item = listWithoutAnswer(download, url);
    fAsking.erase(download);
    WKRetain(download);
    item->handle.reset(download);
    item->saveAs = saveAs;
    item->extensionFilename = string(filename);
    // The engine sends onCreated before returning the promise.
    item->reported = true;
    return item->id;
}

// One that ended before it had an answer, and so a name and a place.
DownloadList::Item* DownloadList::listWithoutAnswer(WKDownloadRef key, const std::string& url)
{
    const auto asked = fAsking.find(key);
    if (asked == fAsking.end()) return nullptr;
    auto made = std::make_unique<Item>();
    made->id = fNext++;
    made->isPrivate = asked->second.isPrivate;
    made->isTor = asked->second.isTor;
    made->leaves = made->isPrivate && (asked->second.visit ? asked->second.visit->expired() : !windowOpen(made->isTor));
    made->visit = asked->second.visit;
    made->secure = asked->second.secure;
    made->tab = asked->second.tab;
    made->page = asked->second.page;
    made->record.container = asked->second.container;
    made->record.url = made->record.requestURL = url;
    auto name = url.substr(0, url.find_first_of("?#"));
    name = name.substr(name.rfind('/') + 1);
    made->record.filename = DisplayText(name.empty() ? AddressHost(url) : name, 200);
    auto* item = made.get();
    fItems.insert(fItems.begin(), std::move(made));
    while (fItems.size() > kKept && !fItems.back()->active()) fItems.pop_back();
    return item;
}

bool DownloadList::mayFollow(WKDownloadRef key)
{
    const auto found = fAsking.find(key);
    if (found == fAsking.end() || found->second.site.empty()) return true;
    const auto asking = std::pair(found->second.isPrivate, found->second.isTor);
    const auto kind = BrowsingKindOf(asking.first, asking.second);
    const auto site = found->second.site;
    const auto container = found->second.container;
    // Those of the page's own session: a visit does not share them.
    const auto of = found->second.visit;
    auto visit = of ? of->lock() : nullptr;
    if (of && !visit) {
        fAsking.erase(found);
        return false;
    }
    auto& sites = visit ? visit->downloadSites : fSites[kind];
    auto& waiting = visit ? visit->heldDownloads : fHeld[kind];
    if (const auto known = sites.find(site); known != sites.end()) {
        if (!known->second) fAsking.erase(found);
        return known->second;
    }
    if (const auto held = waiting.find(site); held != waiting.end()) {
        const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(key)).get())).get());
        if (held->second.size() < 20 && (url.starts_with("https://") || url.starts_with("http://"))) held->second.push_back({ url, found->second.page, container });
        fAsking.erase(found);
        return false;
    }
    waiting[site];
    visit.reset(); // it can end behind the question
    WKRetain(key);
    const auto kept = adopt(key);
    const auto owner = IsWindow(found->second.owner) ? found->second.owner : GetActiveWindow();
    const bool allow = askQuestion(owner, wide(DisplayText(site, 100)) + L" wants to download multiple files",
        std::wstring(L"The page started another download without you clicking or pressing a key. Allow this site to download multiple files until ")
        + (kind == BrowsingKind::Ordinary ? L"Summit is closed?" : kind == BrowsingKind::Tor ? L"the last Tor window closes?"
            : of ? L"the off-the-record visit ends?" : L"the last private window closes?"),
        L"Allow", nullptr, nullptr, nullptr, true);
    if (!shared || fQuitting) return false;
    visit = of ? of->lock() : nullptr;
    const bool open = of ? !!visit : kind == BrowsingKind::Ordinary || windowOpen(asking.second);
    std::vector<HeldDownload> held;
    if (!of || visit)
        if (auto left = (visit ? visit->heldDownloads : fHeld[kind]).extract(site)) held = std::move(left.mapped());
    if (open) (visit ? visit->downloadSites : fSites[kind])[site] = allow;
    if (!allow) fAsking.erase(key);
    else if (open)
        for (const auto& [url, page, container] : held) {
            if (asking.second || fApp.siteHttpsOnly(url)) startSecure(std::make_shared<SecureFile>(url, kind, true), page, visit, container);
            else start(url, page, asking.first, visit, container);
        }
    return allow;
}

// Never over a file, nor over one that is on its way: "name (2).ext".
fs::path DownloadList::freePlace(const fs::path& folder, const std::wstring& name, const Item* own) const
{
    const auto taken = [&](const fs::path& path) {
        std::error_code ignored;
        return fs::exists(fs::symlink_status(path, ignored))
            || std::ranges::any_of(fItems, [&](const auto& item) { return item.get() != own && item->active() && !_wcsicmp(item->target().c_str(), path.c_str()); });
    };
    auto path = folder / name;
    const auto stem = path.stem().wstring(), suffix = path.extension().wstring();
    for (int number = 2; taken(path) && number < 10000; ++number) path = folder / (stem + L" (" + std::to_wstring(number) + L")" + suffix);
    return path;
}

WKStringRef DownloadList::destination(WKDownloadRef key, WKURLResponseRef response, WKStringRef suggested)
{
    if (fQuitting) return nullptr;
    // From an address that is known for malware or deception (#901).
    // The first answer comes before the download is in the list.
    const auto* listed = find(key);
    const auto waiting = fAsking.find(key);
    const auto kind = listed ? BrowsingKindOf(listed->isPrivate, listed->isTor)
        : waiting != fAsking.end() ? BrowsingKindOf(waiting->second.isPrivate, waiting->second.isTor) : BrowsingKind::Ordinary;
    if (const auto source = urlString(adopt(WKURLResponseCopyURL(response)).get()); fApp.siteWarnings->Check(source, kind) != safebrowsing::Threat::None) {
        if (auto* item = find(key)) fail(*item, "Summit stopped it: the address is on a list of dangerous sites");
        fAsking.erase(key);
        for (auto& window : fApp.windows)
            if (GetActiveWindow() == window->hwnd) window->showToast(L"Summit stopped a download from a dangerous site.");
        return nullptr;
    }
    if (!mayFollow(key)) return nullptr;
    auto* item = find(key);
    std::error_code ignored;
    // One made again goes where it would have gone, unless a file is there now.
    fs::path target = item ? item->target() : fs::path();
    // One that ended without https never had a place.
    const bool placed = item && !item->record.path.empty();
    const bool going = item && item->base;
    const int answer = WKURLResponseHTTPStatusCode(response);
    if (going && answer == 416) {
        afresh(*item);
        return nullptr;
    }
    // An error page is not the file: the engine fails it and leaves the file alone.
    if (going && answer >= 400) return wkString(item->partial.wstring()).release();
    if (!placed || fs::exists(target, ignored)) {
        const auto asked = fAsking.extract(key);
        if (!item && asked.empty()) return nullptr;
        const auto id = item ? item->id : 0;
        std::wstring name = placed ? target.filename().wstring() : safeFileName(item && !item->extensionFilename.empty() ? item->extensionFilename : string(suggested));
        std::string problem;
        const auto folder = placed && fs::is_directory(target.parent_path(), ignored) ? target.parent_path() : downloadsPlace(&problem);
        if (!problem.empty())
            for (auto& window : fApp.windows)
                if (!window->closing && GetActiveWindow() == window->hwnd) window->showToast(wide(problem).c_str());
        const bool ask = (fApp.profile.askDownloadPlace || (item && item->saveAs)) && !going;
        if (!ask) target = freePlace(folder, name, item);
        name.resize(32768);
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
        const auto chosen = ask ? chooseFiles(panel, Choose::Save, ownLists) : std::vector { target };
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
            made->leaves = made->isPrivate && (asked.mapped().visit ? asked.mapped().visit->expired() : !windowOpen(made->isTor));
            made->visit = asked.mapped().visit;
            made->record.container = asked.mapped().container;
            made->secure = asked.mapped().secure;
            made->tab = asked.mapped().tab;
            made->page = asked.mapped().page;
            WKRetain(key);
            made->handle.reset(key);
            item = made.get();
            fItems.insert(fItems.begin(), std::move(made));
            while (fItems.size() > kKept && !fItems.back()->pending()) fItems.pop_back();
            item->record.requestURL = urlString(adopt(WKURLRequestCopyURL(adopt(WKDownloadCopyRequest(key)).get())).get());
        }
        item->ownName = !ask;
    }
    item->record.url = urlString(adopt(WKURLResponseCopyURL(response)).get());
    item->record.path = utf8(target.wstring());
    item->record.filename = utf8(target.filename().wstring());
    const auto validator = adopt(WKSummitURLResponseCopyRangeValidator(response));
    // Going on asks with GET.
    const bool plain = item->base || string(adopt(WKURLRequestCopyHTTPMethod(adopt(WKDownloadCopyRequest(key)).get())).get()) == L"GET";
    if (validator && plain) item->record.validator = utf8(string(validator.get()));
    else if (answer != 206) item->record.validator.clear();
    item->record.acceptsRanges = !item->record.validator.empty();
    if (going) {
        if (answer != 206) {
            // It all comes again, over what was there.
            item->base = item->record.received = 0;
            item->record.expected = -1;
            item->restarted = true;
        }
        item->sampled = GetTickCount64();
        item->sampledBytes = item->record.received;
        changed();
        return wkString(item->partial.wstring()).release();
    }
    GUID id {};
    wchar_t unique[40] {};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, unique, std::size(unique))) {
        fail(*item, "Summit could not create the file");
        return nullptr;
    }
    item->held.reset(CreateMutexW(nullptr, FALSE, heldName(unique).c_str()));
    item->partial = target.parent_path() / (std::wstring(unique) + kPartial);
    item->record.partial = true;
    item->record.partialFile = utf8(item->partial.filename().wstring());
    started(*item);
    return wkString(item->partial.wstring()).release();
}

namespace {
// Once: a dialog asked for each file before #954.
void sayPlace(Window& window, const fs::path& folder)
{
    constexpr const wchar_t* key = L"Software\\airOS\\Summit", *name = L"DownloadPlaceShown";
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, nullptr, nullptr) == ERROR_SUCCESS) return;
    const DWORD shown = 1;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &shown, sizeof(shown)) != ERROR_SUCCESS) return;
    window.showToast(L"Downloads go straight to the folder “" + folder.filename().wstring() + L"”", L"Change…", [hwnd = window.hwnd] {
        for (auto& window : Application::shared->windows)
            if (window->hwnd == hwnd) return showPreferences({}, "download-folder");
    });
}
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
            if (item.ownName && !item.isPrivate) sayPlace(*window, item.target().parent_path());
            window->announce(L"Downloading " + wide(item.record.filename));
        }
}

void DownloadList::fail(Item& item, const std::string& error, bool keep)
{
    item.handle.reset();
    item.saving = false;
    item.rate = 0;
    if (keep) keepPartial(item);
    else dropPartial(item);
    item.record.state = State::Failed;
    item.record.error = error.empty() ? "The download failed" : error;
    item.record.finished = int64_t(std::time(nullptr));
    // It goes on by itself in a moment.
    if (item.retryAt) return changed();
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
            dropPartial(*item);
            item->tries = 0;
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
    // A file of this name may have come while it loaded: only a person's word replaces one.
    if (std::error_code ignored; (*next)->ownName && fs::exists((*next)->target(), ignored)) {
        const auto place = freePlace((*next)->target().parent_path(), (*next)->target().filename().wstring(), next->get());
        (*next)->record.path = utf8(place.wstring());
        (*next)->record.filename = utf8(place.filename().wstring());
    }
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
    if (item && item->paused()) {
        item->record.state = State::Cancelled;
        item->record.finished = int64_t(std::time(nullptr));
        // Or once the engine has let go of it.
        if (item->closing) item->record.partial = false;
        else dropPartial(*item);
        return changed();
    }
    // Once Windows checks the file it is there.
    if (!item || !item->handle) return;
    auto handle = std::move(item->handle);
    item->record.state = State::Cancelled;
    item->record.finished = int64_t(std::time(nullptr));
    item->rate = 0;
    item->record.partial = false;
    item->record.partialFile.clear();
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
    item->tries = 0;
    item->reached = 0;
    begin(id);
}

Owned<WKDownloadRef> startDownload(WKWebsiteDataStoreRef store, const std::string& url, const std::string& page, uint64_t offset, const std::string& validator)
{
    // engine/windows/own-downloads.patch.
    using Start = WKDownloadRef (*)(WKContextRef, WKWebsiteDataStoreRef, WKURLRef, WKStringRef page, uint64_t offset, WKStringRef validator);
    static const auto start = [] {
        HMODULE engine = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WKDownloadGetTypeID), &engine);
        return engine ? reinterpret_cast<Start>(GetProcAddress(engine, "WKSummitStartDownloadOfPage")) : nullptr;
    }();
    const auto context = Application::shared->context.get();
    const auto address = adopt(WKURLCreateWithUTF8CString(url.c_str()));
    const auto check = wkString(wide(validator));
    if (start) return adopt(start(context, store, address.get(), wkString(wide(page)).get(), offset, check.get()));
    return adopt(offset ? WKSummitResumeDownload(context, store, address.get(), offset, check.get()) : WKSummitStartDownload(context, store, address.get()));
}

bool DownloadList::start(const std::string& url, const std::string& page, bool isPrivate, const std::shared_ptr<OffTheRecordVisit>& visit, uint32_t container)
{
    if (!visit && container && !(fApp.containers && fApp.containers->store(container))) return false;
    auto download = startDownload(visit ? visit->store.get() : fApp.dataStore(isPrivate, false, container), url, page);
    if (!download) return false;
    track(download.get(), isPrivate, false, nullptr, nullptr, visit, page, container);
    WKRetain(download.get());
    fAsking[download.get()].handle.reset(download.get());
    return true;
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
    auto folder = item && fs::exists(target.parent_path(), ignored) ? target.parent_path() : downloadsPlace();
    ShellExecuteW(owner, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void DownloadList::remove(uint64_t id)
{
    if (std::erase_if(fItems, [&](auto& item) { return item->id == id && !item->pending(); })) changed();
}

void DownloadList::clear()
{
    if (std::erase_if(fItems, [](auto& item) { return !item->pending(); })) changed();
    fFailed = false;
}

void DownloadList::clearForQuit()
{
    clear();
    for (auto& item : fItems) item->isPrivate = true; // paused ones too: their files go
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
    if (fApp.extensions) {
        for (const auto& item : fItems) {
            if (item->isPrivate || item->isTor || item->visit || item->reportFinished) continue;
            if (!item->reported) {
                if (!item->active()) continue; // from a previous run
                item->reported = true;
                fApp.extensions->pageDownload("started", item->id, item->record);
            }
            item->reportFinished = !item->pending();
            fApp.extensions->pageDownload(item->reportFinished ? "finished" : "progress", item->id, item->record);
        }
    }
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
    // Those that can go on are paused.
    for (auto& item : fItems) {
        if (item->retryAt) item->record.state = State::Paused;
        if (!item->handle || item->isPrivate || !item->record.acceptsRanges) continue;
        item->record.state = State::Paused;
    }
    save();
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
