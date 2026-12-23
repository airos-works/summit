// Summit for Linux: the downloads list (Downloads.h).
#include "common/Downloads.h"

#include "common/Browser.h"
#include "core/DownloadText.h"
#include "core/LoadError.h"
#include "core/Address.h"

#include <gio/gio.h>
#include <sys/xattr.h>

#include <algorithm>
#include <ctime>
#include <fstream>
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
    std::thread(PrivateDownload::RemoveLeftovers, std::filesystem::path(fBrowser.downloadDirectory())).detach();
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

void Downloads::track(WebKitDownload* download, bool isPrivate, bool isTor)
{
    auto item = std::make_unique<Item>();
    item->id = fNextId++;
    item->isPrivate = isPrivate;
    item->isTor = isTor;
    item->download = WEBKIT_DOWNLOAD(g_object_ref(download));
    if (auto* request = webkit_download_get_request(download)) {
        const char* uri = webkit_uri_request_get_uri(request);
        item->record.url = item->record.requestURL = uri ? uri : "";
    }
    if (auto* view = webkit_download_get_web_view(download); view && !isPrivate) {
        for (auto& window : Browser::shared().windows())
            for (auto& tab : window->tabs())
                if (tab->view() == view && tab->showsPage())
                    item->referrer = tab->url();
    }
    item->record.started = Now();
    item->sampleTime = NowMs();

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
        bool cancelled = item->cancelled || g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER);
        item->record.state = cancelled ? State::Cancelled : State::Failed;
        item->record.error = cancelled ? std::string() : std::string(error && error->message ? error->message : "The download failed");
        if (!cancelled) {
            g_message("Summit: download %s failed: %s", item->record.url.c_str(), item->record.error.c_str());
            // Once some of it has arrived only the disk or the connection can
            // fail, and the network library's words for that are its own (#777).
            if (item->record.received && !g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_DESTINATION))
                item->record.error = "Connection lost";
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

std::string Downloads::destination(WebKitDownload* download, const std::filesystem::path& target, bool overwrite)
{
    auto* item = itemFor(download);
    if (!item || !item->isPrivate)
        return target.string();
    item->held = PrivateDownload::Create(PrivateDownload::FolderFor(target, fBrowser.downloadDirectory()));
    if (!item->held)
        return target.string();
    item->overwrite = overwrite;
    item->record.path = target.string();
    item->record.filename = target.filename().string();
    return item->held->file().string();
}

void Downloads::finish(Item& item)
{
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

double Downloads::fraction(const Item& item) const
{
    return summit::DownloadFraction(item.record.received, item.record.expected);
}

void Downloads::cancel(uint64_t id)
{
    if (auto* item = findItem(id); item && item->download) {
        item->cancelled = true;
        webkit_download_cancel(item->download);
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
    // The download made again takes its place at the top of the list.
    remove(id);
    webkit_network_session_download_uri(session, url.c_str());
}

void Downloads::open(uint64_t id)
{
    auto* item = findItem(id);
    if (!item || item->record.state != State::Succeeded || item->record.path.empty())
        return;
    auto launch = [path = item->record.path] {
        gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
        if (uri)
            g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
        g_free(uri);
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
    gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    if (!uri)
        return;
    // The file manager selects the file where it can (FileManager1), or the folder opens.
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    std::error_code ignored;
    if (bus && item && std::filesystem::exists(path, ignored)) {
        const char* items[] = { uri, nullptr };
        std::string folder = std::filesystem::path(path).parent_path().string();
        g_dbus_connection_call(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1",
            "ShowItems", g_variant_new("(^ass)", items, ""), nullptr, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr,
            [](GObject* bus, GAsyncResult* result, gpointer data) {
                GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, nullptr);
                if (reply)
                    g_variant_unref(reply);
                else if (gchar* folder = g_filename_to_uri(static_cast<char*>(data), nullptr, nullptr)) {
                    g_app_info_launch_default_for_uri(folder, nullptr, nullptr);
                    g_free(folder);
                }
                g_free(data);
            }, g_strdup(folder.c_str()));
    } else {
        std::string folder = item ? std::filesystem::path(path).parent_path().string() : path;
        if (gchar* folderUri = g_filename_to_uri(folder.c_str(), nullptr, nullptr)) {
            g_app_info_launch_default_for_uri(folderUri, nullptr, nullptr);
            g_free(folderUri);
        }
    }
    if (bus)
        g_object_unref(bus);
    g_free(uri);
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
