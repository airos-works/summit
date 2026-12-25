// Summit for Linux: the downloads list (Downloads.h).
#include "common/Downloads.h"
#include "OtherPrograms.h"
#include "RecentFiles.h"

#include "common/Browser.h"
#include "core/DownloadText.h"
#include "core/LoadError.h"
#include "core/Address.h"
#include "core/LogText.h"

#include <gio/gio.h>
#include <sys/xattr.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <future>
#include <sstream>
#include <thread>

namespace summit::desktop {

namespace {

constexpr size_t kKept = 100;

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

int64_t NowMs()
{
    return g_get_monotonic_time() / 1000;
}

using State = summit::DownloadStatus::State;

} // namespace

void CancelDownload(WebKitDownload* download)
{
    constexpr const char* kCancelled = "summit-cancelled";
    if (g_object_get_data(G_OBJECT(download), kCancelled))
        return;
    g_object_set_data(G_OBJECT(download), kCancelled, GINT_TO_POINTER(1));
    webkit_download_cancel(download);
}

Downloads::Downloads(Browser& browser)
    : fBrowser(browser)
{
}

Downloads::~Downloads()
{
    if (fNotifySource)
        g_source_remove(fNotifySource);
    for (auto& item : fItems) {
        if (item->download) {
            g_signal_handlers_disconnect_by_data(item->download, this);
            g_object_unref(item->download);
        }
    }
}

void Downloads::load(const std::filesystem::path& file)
{
    fFile = file;
    // What private downloads left when everything stopped at once (#788).
    // Not here: the folder may be large, or on a slow disk.
    std::thread([folders = std::vector { std::filesystem::path(fBrowser.downloadDirectory()),
        std::filesystem::path(fBrowser.usualDownloadDirectory()), fBrowser.networkFolder() }] {
        for (const auto& folder : folders)
            PrivateDownload::RemoveLeftovers(folder);
    }).detach();
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return;
    std::stringstream text;
    text << in.rdbuf();
    for (auto& record : summit::DecodeDownloads(text.str())) {
        if (fItems.size() >= kKept)
            break;
        auto item = std::make_unique<Item>();
        item->id = fNextId++;
        item->record = std::move(record);
        // The engine cannot continue a download of an earlier run: one that
        // was cut off is shown as stopped, to be started again.
        if (item->record.state == State::Active || item->record.state == State::Paused) {
            item->record.state = State::Failed;
            if (item->record.error.empty())
                item->record.error = "Summit stopped while it downloaded";
            // What the engine left behind: the piece that arrived, and the
            // empty file that kept its name.
            if (const std::filesystem::path path = item->record.path; path.is_absolute()) {
                std::error_code error;
                auto piece = path;
                piece += ".wkdownload";
                if (std::filesystem::is_regular_file(std::filesystem::symlink_status(piece, error))) {
                    std::filesystem::remove(piece, error);
                    if (std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error)) && !std::filesystem::file_size(path, error) && !error)
                        std::filesystem::remove(path, error);
                }
            }
        }
        fItems.push_back(std::move(item));
    }
}

void Downloads::save()
{
    if (fFile.empty())
        return;
    std::vector<summit::DownloadRecord> records;
    for (auto& item : fItems) {
        if (!item->isPrivate)
            records.push_back(item->record);
    }
    std::error_code ignored;
    auto temporary = fFile;
    temporary += ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out)
            return;
        out << summit::EncodeDownloads(records);
        if (!out)
            return;
    }
    std::filesystem::rename(temporary, fFile, ignored);
}

Downloads::Item* Downloads::findItem(uint64_t id)
{
    for (auto& item : fItems) {
        if (item->id == id)
            return item.get();
    }
    return nullptr;
}

const Downloads::Item* Downloads::find(uint64_t id) const
{
    return const_cast<Downloads*>(this)->findItem(id);
}

Downloads::Item* Downloads::itemFor(WebKitDownload* download)
{
    for (auto& item : fItems) {
        if (item->download == download)
            return item.get();
    }
    return nullptr;
}

bool Downloads::running() const
{
    return std::any_of(fItems.begin(), fItems.end(), [](auto& item) { return item->record.state == State::Active; });
}

void Downloads::track(WebKitDownload* download, WebKitNetworkSession* session)
{
    const auto* file = Browser::fileOf(download);
    const bool isPrivate = webkit_network_session_is_ephemeral(session);
    // As the session was made: the last window of its kind can have closed
    // while the person was asked for a place.
    const bool isTor = Browser::madeAs(session, Browser::SessionKind::Tor) || (file && file->file.From() == summit::HttpsOnly::Window::Tor);
    auto item = std::make_unique<Item>();
    item->id = fNextId++;
    item->isPrivate = isPrivate;
    item->isTor = isTor;
    item->record.container = Browser::containerOf(session);
    // (Not an off-the-record visit's: that is in an ordinary window.)
    item->ofWindows = isTor || Browser::madeAs(session, Browser::SessionKind::Private) || (file && file->isPrivate);
    item->leaves = item->ofWindows && session != (isTor ? fBrowser.fTorSession : fBrowser.fPrivateSession);
    item->download = WEBKIT_DOWNLOAD(g_object_ref(download));
    if (auto* request = webkit_download_get_request(download)) {
        const char* uri = webkit_uri_request_get_uri(request);
        item->record.url = item->record.requestURL = uri ? uri : "";
    }
    // The address asked for, which trying again starts from.
    if (file && !file->file.URL().empty()) {
        item->record.requestURL = file->file.URL();
        item->record.httpsOnly = file->file.Strict();
    }
    if (auto* view = webkit_download_get_web_view(download); view && !isPrivate) {
        for (auto& window : Browser::shared().windows())
            for (auto& tab : window->tabs())
                if (tab->view() == view && tab->showsPage())
                    item->referrer = tab->url();
    }
    item->record.started = Now();
    item->sampleTime = NowMs();

    watch(download);

    report(*item, "started");
    fItems.insert(fItems.begin(), std::move(item));
    while (fItems.size() > kKept && fItems.back()->record.state != State::Active)
        fItems.pop_back();
    save();
    notify();
    // The window in use shows its list, unless an extension took over
    // showing downloads (downloads.setUiOptions).
    if (auto* window = fBrowser.focusedWindow(); window && window->delegate() && !fBrowser.extensions().downloadUIHidden())
        window->delegate()->downloadStarted();
}

void Downloads::watch(WebKitDownload* download)
{
    g_signal_connect(download, "created-destination", G_CALLBACK(+[](WebKitDownload* download, const char* destination, Downloads* self) {
        if (auto* item = self->itemFor(download)) {
            // WPE 2.0 gives a path (older APIs gave a file: URI).
            gchar* path = g_str_has_prefix(destination, "file:") ? g_filename_from_uri(destination, nullptr, nullptr) : g_strdup(destination);
            if (path && !item->held) {
                item->record.path = path;
                item->record.filename = std::filesystem::path(path).filename().string();
            }
            g_free(path);
            self->report(*item, "progress");
            self->save();
            self->notify();
        }
    }), this);
    g_signal_connect(download, "received-data", G_CALLBACK(+[](WebKitDownload* download, guint64, Downloads* self) {
        auto* item = self->itemFor(download);
        if (!item)
            return;
        item->record.received = webkit_download_get_received_data_length(download);
        if (auto* response = webkit_download_get_response(download)) {
            guint64 length = webkit_uri_response_get_content_length(response);
            item->record.expected = length ? static_cast<int64_t>(length) : -1;
            if (const char* uri = webkit_uri_response_get_uri(response))
                item->record.url = uri;
        }
        // The speed over the last second or so.
        int64_t now = NowMs();
        if (now - item->sampleTime >= 1000) {
            double rate = (item->record.received - item->sampleBytes) * 1000.0 / (now - item->sampleTime);
            item->rate = item->rate ? item->rate * 0.5 + rate * 0.5 : rate;
            item->sampleTime = now;
            item->sampleBytes = item->record.received;
        }
        if (now - item->reported >= 1000)
            self->report(*item, "progress");
        self->changedSoon();
    }), this);
    g_signal_connect(download, "failed", G_CALLBACK(+[](WebKitDownload* download, GError* error, Downloads* self) {
        auto* item = self->itemFor(download);
        if (!item)
            return;
        bool cancelled = item->stopped.empty() && (item->cancelled || g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER));
        item->record.state = cancelled ? State::Cancelled : State::Failed;
        item->record.error = cancelled ? std::string() : std::string(error && error->message ? error->message : "The download failed");
        if (!cancelled) {
            g_message("Summit: download %s failed: %s", log::Address(item->record.url), log::Private(item->record.error));
            // Once some of it has arrived only the disk or the connection can
            // fail, and the network library's words for that are its own (#777).
            if (item->record.received && !g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_DESTINATION))
                item->record.error = "Connection lost";
            if (!item->stopped.empty())
                item->record.error = item->stopped;
        }
        // The partial file is no use without a way to continue it.
        if (item->held)
            item->held.reset();
        else if (!item->record.path.empty()) {
            std::error_code ignored;
            std::filesystem::remove(item->record.path, ignored);
        }
    }), this);
    g_signal_connect(download, "finished", G_CALLBACK(+[](WebKitDownload* download, Downloads* self) {
        if (auto* item = self->itemFor(download))
            self->finish(*item);
    }), this);
}

void Downloads::replace(WebKitDownload* download, WebKitDownload* next)
{
    auto* item = itemFor(download);
    if (!item)
        return;
    g_signal_handlers_disconnect_by_data(download, this);
    g_object_unref(download);
    item->download = WEBKIT_DOWNLOAD(g_object_ref(next));
    item->sampleTime = NowMs();
    watch(next);
}

std::set<uint32_t> Downloads::containers() const
{
    std::set<uint32_t> containers;
    for (const auto& item : fItems)
        if (item->download && item->record.container)
            containers.insert(item->record.container);
    return containers;
}

void Downloads::containerRemoved(uint32_t container)
{
    // (They end later: the list stays as it is meanwhile.)
    for (const auto& item : fItems)
        if (item->download && item->record.container == container) {
            item->stopped = "Its container has been removed";
            CancelDownload(item->download);
        }
}

uint64_t Downloads::stopped(WebKitDownload* download, const std::string& why)
{
    auto* item = itemFor(download);
    if (!item)
        return 0;
    item->stopped = why;
    return item->id;
}

std::string Downloads::destination(WebKitDownload* download, const std::filesystem::path& target, bool overwrite)
{
    auto* item = itemFor(download);
    const bool direct = fBrowser.networkWrites(target);
    if (!item || (!item->isPrivate && direct))
        return target.string();
    const auto folder = fBrowser.networkFolder();
    item->held = PrivateDownload::Create(direct ? PrivateDownload::FolderFor(target, folder) : folder);
    if (!item->held)
        return target.string();
    item->overwrite = overwrite;
    item->record.path = target.string();
    item->record.filename = target.filename().string();
    return item->held->file().string();
}

struct Downloads::Move {
    uint64_t id = 0;
    std::filesystem::path from, folder;
    std::atomic<bool> stop { false };
    std::unique_ptr<PrivateDownload> there;
    std::string error;
    std::promise<void> ending;
    std::future<void> end = ending.get_future();
};

void Downloads::moveToDisk(Item& item)
{
    // On a thread: the file may be large and the disk slow.
    auto move = std::make_shared<Move>();
    move->id = item.id;
    move->from = item.held->file();
    move->folder = std::filesystem::path(item.record.path).parent_path();
    item.move = move;
    std::thread([move] {
        move->there = PrivateDownload::Copy(move->from, move->folder, move->stop, move->error);
        move->ending.set_value();
        g_idle_add_once([](gpointer data) {
            const std::unique_ptr<std::shared_ptr<Move>> move(static_cast<std::shared_ptr<Move>*>(data));
            if (auto* item = Browser::shared().downloads().findItem((*move)->id); item && item->move == *move)
                Browser::shared().downloads().moved(*item);
        }, new std::shared_ptr<Move>(move));
    }).detach();
    notify();
}

void Downloads::moved(Item& item)
{
    if (!item.download)
        return;
    if (item.move->there)
        item.held = std::move(item.move->there);
    else if (item.cancelled)
        item.record.state = State::Cancelled;
    else {
        item.record.state = State::Failed;
        item.record.error = "The file could not be saved in " + item.move->folder.string() + ": " + item.move->error;
    }
    finish(item);
}

void Downloads::quit()
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (size_t i = 0; i < fItems.size(); ++i) {
        auto& item = *fItems[i];
        if (!item.move || !item.download)
            continue;
        if (item.move->end.wait_until(until) != std::future_status::ready) {
            item.move->stop = true;
            // (A disk that answers no more does not keep Summit from ending.)
            if (item.move->end.wait_for(std::chrono::seconds(2)) != std::future_status::ready)
                continue;
        }
        if (!item.move->there && !item.cancelled && !item.isPrivate) {
            // The file is complete: into the folder for downloads rather than lost.
            item.record.path = (std::filesystem::path(fBrowser.downloadDirectory()) / item.record.filename).string();
            item.overwrite = false;
            finish(item);
        } else
            moved(item);
    }
}

void Downloads::finish(Item& item)
{
    if (item.record.state == State::Active && item.held && !item.move
        && PrivateDownload::FolderFor(item.record.path, item.held->file().parent_path()) != item.held->file().parent_path()) {
        moveToDisk(item);
        return;
    }
    // "failed" comes before "finished" for a download that failed.
    if (item.record.state == State::Active) {
        item.record.state = State::Succeeded;
        item.record.received = webkit_download_get_received_data_length(item.download);
        item.record.expected = static_cast<int64_t>(item.record.received);
        if (item.held) {
            std::string error;
            if (const auto kept = item.held->keep(item.record.path, item.overwrite, error); !kept.empty()) {
                item.record.path = kept.string();
                item.record.filename = kept.filename().string();
            } else {
                item.record.state = State::Failed;
                item.record.error = "The file could not be saved: " + error;
            }
        }
    }
    item.held.reset();
    item.record.finished = Now();
    item.rate = 0;
    // Where the file came from (#436), as Chrome and Firefox record it on
    // Linux (the freedesktop.org xattr names file managers show): normal
    // windows only, unless Preferences turned it off.
    if (item.record.state == State::Succeeded && !item.isPrivate && fBrowser.profile().recordDownloadOrigin && !item.record.path.empty()) {
        auto plain = [](const std::string& url) {
            if (url.rfind("https://", 0) && url.rfind("http://", 0))
                return std::string();
            // Without user name and password.
            const size_t start = url.find("//") + 2;
            const size_t end = url.find_first_of("/?#", start);
            const size_t at = url.rfind('@', end == std::string::npos ? url.size() : end);
            return at != std::string::npos && at >= start ? url.substr(0, start) + url.substr(at + 1) : url;
        };
        const std::string origin = plain(item.record.url), referrer = plain(item.referrer);
        if (!origin.empty())
            setxattr(item.record.path.c_str(), "user.xdg.origin.url", origin.data(), origin.size(), 0);
        if (!referrer.empty())
            setxattr(item.record.path.c_str(), "user.xdg.referrer.url", referrer.data(), referrer.size(), 0);
    }
    report(item, "finished");
    g_signal_handlers_disconnect_by_data(item.download, this);
    g_object_unref(item.download);
    item.download = nullptr;
    if (item.record.container)
        fBrowser.scheduleTemporaryCheck();
    if (item.leaves && !fBrowser.fQuitting) {
        const bool tor = item.isTor;
        remove(item.id);
        if (tor)
            fBrowser.stopTorUnlessUsed();
        return;
    }
    save();
    notify();
}

void Downloads::report(Item& item, const char* event)
{
    item.reported = NowMs();
    fBrowser.extensions().pageDownload(event, item.id, item.record, item.isPrivate);
}

std::string Downloads::statusText(const Item& item) const
{
    summit::DownloadStatus status;
    status.state = item.record.state;
    status.received = item.record.received;
    status.expected = item.record.expected;
    status.rate = item.rate;
    status.host = summit::LoadFailureHost(item.record.url);
    status.error = item.record.error;
    if (item.record.state == State::Succeeded && !item.record.path.empty()) {
        std::error_code ignored;
        status.missing = !std::filesystem::exists(item.record.path, ignored);
    }
    return summit::DownloadStatusText(status);
}

std::string Downloads::fileToDrag(uint64_t id) const
{
    const auto* item = find(id);
    std::error_code ignored;
    return item && item->record.state == State::Succeeded && std::filesystem::is_regular_file(item->record.path, ignored) ? item->record.path : "";
}

void Downloads::draggedAway(uint64_t id) const
{
    if (const auto* item = find(id); item && item->isPrivate)
        RecentFiles().keepOut(item->record.path, 60);
}

double Downloads::fraction(const Item& item) const
{
    return summit::DownloadFraction(item.record.received, item.record.expected);
}

void Downloads::cancel(uint64_t id)
{
    if (auto* item = findItem(id); item && item->download) {
        item->cancelled = true;
        if (item->move)
            item->move->stop = true;
        else
            CancelDownload(item->download);
    }
}

void Downloads::retry(uint64_t id)
{
    auto* item = findItem(id);
    if (!item || item->download || item->record.requestURL.empty())
        return;
    std::string url = item->record.requestURL;
    bool isPrivate = item->isPrivate, isTor = item->isTor;
    // A Tor window's download goes again through tor only, while Tor
    // windows are open (never outside Tor).
    WebKitNetworkSession* session = isTor ? fBrowser.fTorSession : fBrowser.session(isPrivate);
    if (!session)
        return;
    // Nor a container's outside it (#528).
    const uint32_t container = item->record.container;
    if (container && !fBrowser.findContainer(container)) {
        if (auto* window = fBrowser.focusedWindow(); window && window->delegate())
            window->delegate()->notice("The download was not started: its container has been removed");
        return;
    }
    auto wanted = std::make_unique<Browser::FileDownload>();
    wanted->file = summit::SecureFile(url, summit::BrowsingKindOf(isPrivate, isTor),
        item->record.httpsOnly || fBrowser.siteHttpsOnly(url));
    wanted->isPrivate = isPrivate;
    wanted->container = container;
    // The download made again takes its place at the top of the list.
    remove(id);
    fBrowser.startFile(std::move(wanted));
}

void Downloads::open(uint64_t id)
{
    auto* item = findItem(id);
    if (!item || item->record.state != State::Succeeded || item->record.path.empty())
        return;
    auto launch = [path = item->record.path, isPrivate = item->isPrivate] {
        if (isPrivate)
            RecentFiles().keepOut(path, 60);
        g_autofree gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
        g_autoptr(GAppLaunchContext) context = LaunchContext();
        if (uri)
            g_app_info_launch_default_for_uri(uri, context, nullptr);
    };
    // Programs, scripts, packages and web pages ask first, naming the site
    // (#436, as Chrome and Firefox warn on dangerous types).
    Window* window = fBrowser.focusedWindow();
    // A Tor window's download opens in another program, outside Tor (as
    // air/OS's Downloads panel, #556): it asks every time, whatever the type.
    if (item->isTor) {
        if (!window || !window->delegate())
            return;
        window->delegate()->confirm("Open Outside Tor?",
            "Another application opens this file outside Tor. If the file loads anything from the internet (a document's "
            "images or fonts, a playlist, a media stream), it does so without Tor, which shows sites your real address.",
            "Open", [launch](bool open) {
                if (open)
                    launch();
            });
        return;
    }
    if (!summit::RiskyToOpen(item->record.filename.empty() ? item->record.path : item->record.filename) || !window || !window->delegate()) {
        launch();
        return;
    }
    std::string site = summit::AddressHost(item->record.url);
    if (site.empty())
        site = "an unknown site";
    const std::string name = std::filesystem::path(item->record.path).filename().string();
    window->delegate()->confirm("Open “" + name + "”?",
        "It came from " + site + ". Files like this can run programs, install software or open as a local web page. "
        "Open it only if you trust where it came from.", "Open", [launch](bool open) {
            if (open)
                launch();
        });
}

void Downloads::show(uint64_t id)
{
    auto* item = findItem(id);
    std::string path = item && !item->record.path.empty() ? item->record.path : fBrowser.downloadDirectory();
    if (item && item->isPrivate)
        RecentFiles().keepOut(item->record.path);
    fBrowser.showInFolder(path);
}

void Downloads::remove(uint64_t id)
{
    auto it = std::find_if(fItems.begin(), fItems.end(), [&](auto& item) { return item->id == id; });
    if (it == fItems.end() || (*it)->download)
        return;
    fItems.erase(it);
    save();
    notify();
}

void Downloads::windowsClosed(bool tor)
{
    bool changed = false;
    std::erase_if(fItems, [&](auto& item) {
        if (!item->ofWindows || item->isTor != tor)
            return false;
        item->leaves = true;
        changed = changed || !item->download;
        return !item->download;
    });
    if (changed)
        notify();
}

bool Downloads::leaving(bool tor) const
{
    return std::any_of(fItems.begin(), fItems.end(), [&](auto& item) { return item->leaves && item->download && item->isTor == tor; });
}

void Downloads::clear()
{
    std::erase_if(fItems, [](auto& item) { return !item->download; });
    save();
    notify();
}

// Progress: the interfaces redraw at most four times a second.
void Downloads::changedSoon()
{
    if (fNotifySource)
        return;
    fNotifySource = g_timeout_add(250, [](gpointer self) -> gboolean {
        auto* downloads = static_cast<Downloads*>(self);
        downloads->fNotifySource = 0;
        downloads->notify();
        return G_SOURCE_REMOVE;
    }, this);
}

void Downloads::notify()
{
    if (fNotifySource) {
        g_source_remove(fNotifySource);
        fNotifySource = 0;
    }
    for (auto& window : fBrowser.windows()) {
        if (window->delegate())
            window->delegate()->downloadsChanged();
    }
}

} // namespace summit::desktop
