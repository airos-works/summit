#pragma once

#include "Browser.h"
#include "core/DownloadHistory.h"
#include "core/HttpsOnly.h"

#include <WebKit/WKDownloadRef.h>
#include <thread>

// engine/windows: a download of its own, for one that is made again.
extern "C" __declspec(dllimport) WKDownloadRef WKSummitStartDownload(WKContextRef, WKWebsiteDataStoreRef, WKURLRef);

struct ITaskbarList3;

namespace summit::win {
struct Tab;

// The downloads of all windows, as the downloads panel (DownloadPanel.h)
// lists them: the engine's as they go, and the finished ones of earlier runs
// (core/DownloadHistory.h, downloads.json). Private windows' downloads are
// never written there. Only the UI thread uses it.
class DownloadList {
public:
    struct Item {
        uint64_t id = 0;
        DownloadRecord record;
        bool isPrivate = false, isTor = false;
        int64_t tab = 0; // whose page began it
        std::optional<std::weak_ptr<OffTheRecordVisit>> visit; // #902
        // Over https first (SecureFiles.cpp): a Tor window's.
        std::shared_ptr<SecureFile> secure;
        // Until its last byte has come: the engine's download, which writes
        // to partial.
        Owned<WKDownloadRef> handle;
        fs::path partial;
        // Says to other Summits that partial is in use, as long as this
        // process lives (#788).
        std::unique_ptr<void, decltype(&CloseHandle)> held { nullptr, CloseHandle };
        // Windows checks the finished file before it gets its name.
        bool saving = false;
        // The last window of its kind closed: it leaves the list when it ends.
        bool leaves = false;
        // Summit named it, so it never replaces a file.
        bool ownName = false;
        double rate = 0; // bytes a second lately
        ULONGLONG sampled = 0;
        uint64_t sampledBytes = 0;
        fs::path target() const { return fs::path(wide(record.path)); }
        bool active() const { return record.state == DownloadStatus::State::Active; }
    };
    explicit DownloadList(Application&);
    ~DownloadList();

    // A download of a page in this window (or one made again). from: the page
    // began it; a second one without a click or key in between waits for the
    // question about multiple files (#436).
    void track(WKDownloadRef, bool isPrivate, bool isTor, std::shared_ptr<SecureFile> = nullptr, Tab* from = nullptr,
        std::shared_ptr<OffTheRecordVisit> = nullptr); // from's, without it
    // A file nobody has asked for yet, not of a Tor window (startSecure).
    bool start(const std::string& url, bool isPrivate, const std::shared_ptr<OffTheRecordVisit>& = nullptr);
    // One that comes over https first (#343), a Tor window's always.
    bool startSecure(std::shared_ptr<SecureFile>, const std::shared_ptr<OffTheRecordVisit>& = nullptr);
    // Newest first.
    const std::vector<std::unique_ptr<Item>>& items() const { return fItems; }
    Item* find(uint64_t id) const;
    std::wstring statusText(const Item&) const;
    size_t running() const;
    // How much of the running downloads has come, 0 to 1; -1 when a size is
    // not known, nullopt when nothing runs.
    std::optional<double> progress() const;
    // One failed since the panel was last open.
    bool failed() const { return fFailed; }
    void seen();

    void cancel(uint64_t id);
    void retry(uint64_t id);
    // The file in its program. Programs, scripts and the like ask first.
    void open(uint64_t id, HWND owner);
    // The file in its folder; without an item, the Downloads folder.
    void show(uint64_t id, HWND owner);
    void remove(uint64_t id);
    void clear(); // those that are not running
    // Downloads of private windows leave the list with the last private
    // window, those of Tor windows with the last Tor window. The files stay.
    void windowClosed();
    // The last window of the kind closed.
    void answersEnd(BrowsingKind kind) { fSites.WindowsClosed(kind); fHeld.WindowsClosed(kind); }
    // Tor stays up for it although its windows are closed.
    bool runsInTor() const;
    // As clear(), and those that are running are not kept for the next start.
    void clearForQuit();

    // The last window closed: ends the message loop once the downloads stopped.
    void quit();

private:
    struct Client;
    struct Check;
    Item* find(WKDownloadRef) const;
    fs::path freePlace(const fs::path& folder, const std::wstring& name, const Item* own) const;
    WKStringRef destination(WKDownloadRef, WKURLResponseRef, WKStringRef suggested); // where it is written
    void started(Item&);
    void fail(Item&, const std::string& error);
    bool stoppedInsecure(WKDownloadRef, bool answered); // whether a question comes in place of the error
    void askInsecure(uint64_t id);
    void begin(uint64_t id); // again
    bool windowOpen(bool isTor) const; // a private one, or a Tor one
    void dropEnded();
    bool torOpen() const;
    void check();
    void changed();
    void progressed();
    void notify();
    void save() const;
    void taskbar();

    Application& fApp;
    const fs::path fFile;
    std::vector<std::unique_ptr<Item>> fItems;
    // Those whose place the person has yet to choose.
    struct Asking {
        bool isPrivate = false, isTor = false;
        std::shared_ptr<SecureFile> secure;
        Owned<WKDownloadRef> handle; // of one that no page holds
        std::string site; // a page's second download by itself: its site
        HWND owner = nullptr;
        int64_t tab = 0;
        std::optional<std::weak_ptr<OffTheRecordVisit>> visit;
    };
    bool mayFollow(WKDownloadRef); // asks
    // Until Summit ends; private and Tor windows' sites apart. A visit has its own.
    PerBrowsingKind<std::map<std::string, bool>> fSites;
    PerBrowsingKind<std::map<std::string, std::vector<std::string>>> fHeld; // while the question shows
    std::map<WKDownloadRef, Asking> fAsking;
    uint64_t fNext = 1;
    std::unique_ptr<Check> fCheck;
    std::jthread fLeftovers;
    UINT_PTR fCheckTimer = 0, fChangeTimer = 0;
    size_t fCancelling = 0;
    bool fQuitting = false, fFailed = false;
    ITaskbarList3* fTaskbar = nullptr;
};

std::filesystem::path downloadsFolder(); // Windows' own
// The folder of Preferences (#954), or Windows' own when that one cannot be used: `problem` says so.
std::filesystem::path downloadsPlace(std::string* problem = nullptr);
// A name that Windows takes and that does nothing by itself in a folder.
std::wstring safeFileName(std::wstring);
// Puts a finished file in its place, with Windows' mark for files from the
// internet (source: the address, or about:internet). Not on the main thread; COM is started there.
bool saveFile(const std::filesystem::path& partial, const std::filesystem::path& target, const std::wstring& source, const std::stop_token&);
}
