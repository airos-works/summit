// Summit for Linux: the downloads list (Downloads.h).
#include "common/Downloads.h"
#include "OtherPrograms.h"
#include "RecentFiles.h"

#include "common/Browser.h"
#include "core/DownloadText.h"
#include "core/LoadError.h"
#include "core/Address.h"
#include "core/LogText.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <sys/xattr.h>
#include <unistd.h>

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

// What the engine writes while a download runs.
std::filesystem::path PieceOf(const Downloads::Item& item)
{
    std::filesystem::path piece = item.held ? item.held->file() : std::filesystem::path(item.record.path);
    if (!piece.empty())
        piece += ".wkdownload";
    return piece;
}

uint64_t SizeOfPiece(const Downloads::Item& item)
{
    const auto piece = PieceOf(item);
    std::error_code error;
    if (!piece.is_absolute() || !std::filesystem::is_regular_file(std::filesystem::symlink_status(piece, error)))
        return 0;
    const auto size = std::filesystem::file_size(piece, error);
    return error ? 0 : size;
}

// The empty file that keeps a download's name.
bool KeepsName(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error)) && !std::filesystem::file_size(path, error) && !error;
}

// Another download would else take it, and write over what has arrived.
void KeepName(const Downloads::Item& item)
{
    if (item.held || item.record.path.empty())
        return;
    if (const int file = ::open(item.record.path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0666); file >= 0)
        ::close(file);
}

} // namespace

namespace {

using ResumeCall = WebKitDownload* (*)(WebKitNetworkSession*, const char* uri, const char* referrer, guint64 from, const char* validator);

ResumeCall EngineResume()
{
    static const auto function = reinterpret_cast<ResumeCall>(dlsym(RTLD_DEFAULT, "webkit_summit_network_session_resume_download"));
    return function;
}

} // namespace

bool CanContinueDownloads()
{
    return EngineResume();
}

WebKitDownload* ContinueDownload(WebKitNetworkSession* session, const std::string& url, const std::string& referrer, uint64_t from, const std::string& validator)
{
    return EngineResume() ? EngineResume()(session, url.c_str(), referrer.empty() ? nullptr : referrer.c_str(), from, validator.c_str()) : nullptr;
}

WebKitDownload* DownloadAgain(WebKitNetworkSession* session, const std::string& url, const std::string& referrer)
{
    using Call = WebKitDownload* (*)(WebKitNetworkSession*, const char* uri, const char* referrer);
    static const auto function = reinterpret_cast<Call>(dlsym(RTLD_DEFAULT, "webkit_summit_network_session_download_again"));
    return function ? function(session, url.c_str(), referrer.empty() ? nullptr : referrer.c_str())
        : webkit_network_session_download_uri(session, url.c_str());
}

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
    // Before the engine starts a process.
    if (CanContinueDownloads())
        g_setenv("SUMMIT_KEEP_PARTIAL_DOWNLOADS", "1", TRUE);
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
        const uint64_t arrived = item->record.partial && CanContinueDownloads() ? SizeOfPiece(*item) : 0;
        if (arrived)
            item->record.received = arrived;
        if (arrived && item->record.CanResume() && !item->record.validator.empty()) {
            if (item->record.state == State::Active)
                item->record.interrupted = true;
            if (item->record.state != State::Failed)
                item->record.state = State::Paused;
            // Summit may have ended without a chance to (a crash).
            KeepName(*item);
        } else if (item->record.state == State::Active || item->record.state == State::Paused) {
            // It cannot be continued: it is shown as stopped, to be started again.
            item->record.partial = item->record.interrupted = false;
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
    // One may have been the last to need a temporary container.
    fBrowser.scheduleTemporaryCheck();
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
        item->sentReferrer = file->referrer;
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
    while (fItems.size() > kKept && fItems.back()->record.state != State::Active) {
        discard(*fItems.back());
        fItems.pop_back();
    }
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
            self->answered(*item);
            self->report(*item, "progress");
            self->save();
            self->notify();
        }
    }), this);
    g_signal_connect(download, "received-data", G_CALLBACK(+[](WebKitDownload* download, guint64, Downloads* self) {
        auto* item = self->itemFor(download);
        if (!item)
            return;
        item->record.received = item->before + webkit_download_get_received_data_length(download);
        if (auto* response = webkit_download_get_response(download)) {
            guint64 length = webkit_uri_response_get_content_length(response);
            const bool known = item->record.expected > 0;
            item->record.expected = length ? static_cast<int64_t>(item->before + length) : -1;
            if (!known && length)
                self->save(); // for the list after a crash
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
        // Paused, or cut off: what has arrived waits for the rest. A server
        // that answers with an error keeps nothing from being tried again,
        // unless it says that there is no such rest.
        auto* response = webkit_download_get_response(download);
        const int status = !item->started && response ? static_cast<int>(webkit_uri_response_get_status_code(response)) : 0;
        const uint64_t arrived = item->record.acceptsRanges && !item->cancelled && item->stopped.empty() && status != 206 && status != 416 ? SizeOfPiece(*item) : 0;
        const bool pausing = std::exchange(item->pausing, false);
        if (arrived) {
            item->record.partial = true;
            item->record.received = arrived;
            KeepName(*item);
        }
        if (arrived && (pausing || self->fBrowser.fQuitting)) {
            item->record.state = State::Paused;
            item->record.error.clear();
            return;
        }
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
        if (arrived)
            return;
        item->record.partial = true;
        self->discard(*item);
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
    item->started = false;
    item->sampleTime = NowMs();
    watch(next);
}

std::set<uint32_t> Downloads::containers() const
{
    std::set<uint32_t> containers;
    for (const auto& item : fItems)
        if ((item->download || item->record.state == State::Paused) && item->record.container)
            containers.insert(item->record.container);
    return containers;
}

void Downloads::containerRemoved(uint32_t container)
{
    // (They end later: the list stays as it is meanwhile.)
    for (const auto& item : fItems)
        if (item->record.container != container)
            continue;
        else if (item->download) {
            item->stopped = "Its container has been removed";
            CancelDownload(item->download);
        } else if (item->record.partial) {
            // Paused, or cut off: it cannot go on, and what has arrived came
            // with the container's cookies.
            if (item->record.state == State::Paused) {
                item->record.state = State::Failed;
                item->record.error = "Its container has been removed";
            }
            discard(*item);
        }
    save();
    notify();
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
    // The person let it take the place of an unfinished one's file.
    for (const auto& other : fItems)
        if (overwrite && other.get() != item && !other->download && other->record.partial && other->record.path == target.string()) {
            discard(*other);
            other->record.state = State::Failed;
            other->record.error = "Another file was saved in its place";
        }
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
        item.record.received = item.before + webkit_download_get_received_data_length(item.download);
        item.record.partial = item.record.interrupted = false;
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
    const bool paused = item.record.state == State::Paused;
    if (!item.record.partial)
        item.held.reset();
    item.record.finished = paused ? 0 : Now();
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
    report(item, paused ? "progress" : "finished");
    g_signal_handlers_disconnect_by_data(item.download, this);
    g_object_unref(item.download);
    item.download = nullptr;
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
    status.interrupted = item.record.interrupted;
    status.resumable = canResume(item);
    status.restarted = item.again;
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
    // (Of unknown size: a bar that moves by itself is for one that runs.)
    return item.record.state != State::Active && item.record.expected <= 0 ? 0 : summit::DownloadFraction(item.record.received, item.record.expected);
}

void Downloads::cancel(uint64_t id)
{
    if (auto* item = findItem(id); item && item->download) {
        item->cancelled = true;
        if (item->move)
            item->move->stop = true;
        else
            CancelDownload(item->download);
    } else if (item && item->record.partial) {
        discard(*item);
        item->record.state = State::Cancelled;
        item->record.finished = Now();
        report(*item, "finished");
        save();
        notify();
    }
}

void Downloads::answered(Item& item)
{
    item.started = true;
    auto* response = webkit_download_get_response(item.download);
    if (!response)
        return;
    summit::DownloadAnswer answer;
    answer.status = static_cast<int>(webkit_uri_response_get_status_code(response));
    if (auto* headers = webkit_uri_response_get_http_headers(response)) {
        const auto field = [headers](const char* name) {
            const char* value = soup_message_headers_get_one(headers, name);
            return std::string(value ? value : "");
        };
        answer.acceptRanges = field("Accept-Ranges");
        answer.contentEncoding = field("Content-Encoding");
        answer.etag = field("ETag");
        answer.lastModified = field("Last-Modified");
    }
    // The whole file once more: it changed on the server, or that sends no parts.
    if (item.before && answer.status != 206) {
        item.before = 0;
        item.again = true;
        item.record.received = 0;
        item.record.expected = -1;
    }
    item.record.validator = item.isPrivate || !CanContinueDownloads() ? std::string() : summit::DownloadValidator(answer);
    item.record.acceptsRanges = item.record.partial = !item.record.validator.empty();
}

void Downloads::discard(Item& item)
{
    if (!std::exchange(item.record.partial, false))
        return;
    std::error_code ignored;
    if (item.held)
        item.held.reset();
    else if (const std::filesystem::path path = item.record.path; path.is_absolute()) {
        std::filesystem::remove(PieceOf(item), ignored);
        if (KeepsName(path))
            std::filesystem::remove(path, ignored);
    }
}

bool Downloads::canPause(const Item& item) const
{
    return item.record.state == State::Active && item.download && item.started && !item.move && !item.pausing && item.record.acceptsRanges && item.record.received;
}

bool Downloads::canResume(const Item& item) const
{
    return (item.record.state == State::Paused || item.record.state == State::Failed) && !item.download && item.record.CanResume();
}

void Downloads::pause(uint64_t id)
{
    if (auto* item = findItem(id); item && canPause(*item)) {
        item->pausing = true;
        CancelDownload(item->download);
    }
}

void Downloads::resume(uint64_t id)
{
    auto* item = findItem(id);
    if (!item || item->download)
        return;
    const uint64_t arrived = canResume(*item) ? SizeOfPiece(*item) : 0;
    // What goes on below does so in the ordinary session, as an ordinary
    // window: never a private or Tor window's file, which retry() asks for in
    // its own.
    if (!arrived || item->isPrivate || item->isTor) {
        retry(id);
        return;
    }
    if (containerGone(*item))
        return;
    // Another file may have taken its name.
    if (std::error_code ignored; !item->held && std::filesystem::exists(item->record.path, ignored) && !KeepsName(item->record.path)) {
        const std::filesystem::path wanted = item->record.path, piece = PieceOf(*item);
        auto target = wanted;
        for (int n = 2; std::filesystem::exists(target, ignored) && n < 1000; ++n)
            target = NumberedFile(wanted, n);
        item->record.path = target.string();
        item->record.filename = target.filename().string();
        std::filesystem::rename(piece, PieceOf(*item), ignored);
    }
    auto file = std::make_unique<Browser::FileDownload>();
    file->file = summit::SecureFile(item->record.requestURL, summit::HttpsOnly::Window::Ordinary, item->record.httpsOnly || fBrowser.siteHttpsOnly(item->record.requestURL));
    file->again = true;
    file->from = arrived;
    file->validator = item->record.validator;
    file->referrer = item->sentReferrer;
    file->container = item->record.container;
    auto* download = fBrowser.startFile(std::move(file));
    if (!download)
        return;
    item->download = WEBKIT_DOWNLOAD(g_object_ref(download));
    item->before = item->record.received = item->sampleBytes = arrived;
    item->started = item->again = item->cancelled = false;
    item->stopped.clear();
    item->rate = 0;
    item->sampleTime = NowMs();
    item->record.state = State::Active;
    item->record.error.clear();
    item->record.interrupted = false;
    item->record.finished = 0;
    watch(download);
    report(*item, "progress");
    save();
    notify();
}

std::string Downloads::continues(WebKitDownload* download)
{
    auto* item = itemFor(download);
    if (!item || !item->before)
        return {};
    return item->held ? item->held->file().string() : item->record.path;
}

bool Downloads::containerGone(const Item& item) const
{
    if (!item.record.container || fBrowser.findContainer(item.record.container))
        return false;
    if (auto* window = fBrowser.focusedWindow(); window && window->delegate())
        window->delegate()->notice("The download was not started: its container has been removed");
    return true;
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
    if (containerGone(*item))
        return;
    auto wanted = std::make_unique<Browser::FileDownload>();
    wanted->file = summit::SecureFile(url, summit::BrowsingKindOf(isPrivate, isTor),
        item->record.httpsOnly || fBrowser.siteHttpsOnly(url));
    wanted->isPrivate = isPrivate;
    wanted->container = item->record.container;
    wanted->referrer = item->sentReferrer;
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
    discard(**it);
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

void Downloads::clear(bool paused)
{
    std::erase_if(fItems, [this, paused](auto& item) {
        if (item->download || (item->record.state == State::Paused && !paused))
            return false;
        discard(*item);
        return true;
    });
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
