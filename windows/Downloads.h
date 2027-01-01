#pragma once

#include "Browser.h"
#include "core/DownloadHistory.h"
#include "core/HttpsOnly.h"

#include <WebKit/WKDownloadRef.h>
#include <thread>

// engine/windows: a download of its own, for one that is made again.
extern "C" __declspec(dllimport) WKDownloadRef WKSummitStartDownload(WKContextRef, WKWebsiteDataStoreRef, WKURLRef);
// The rest of one that stopped after so many bytes, into the same file (#955);
// all of it when the file on the server is another one by now.
extern "C" __declspec(dllimport) WKDownloadRef WKSummitResumeDownload(WKContextRef, WKWebsiteDataStoreRef, WKURLRef, uint64_t offset, WKStringRef validator);
// Null when the server cannot send the rest of the file.
extern "C" __declspec(dllimport) WKStringRef WKSummitURLResponseCopyRangeValidator(WKURLResponseRef);

struct ITaskbarList3;

namespace summit::win {
// A download as the page at `page` would make it, with the site's cookies
// (#1220); from the byte `offset` on as WKSummitResumeDownload.
Owned<WKDownloadRef> startDownload(WKWebsiteDataStoreRef, const std::string& url, const std::string& page, uint64_t offset = 0, const std::string& validator = {});
}

namespace summit::win {
struct Tab;

// One that waits for the question about its site, with its page and container.
struct HeldDownload {
    std::string url, page;
    uint32_t container = 0;
};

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
        std::string page; // the address of the page it came from (#1220), never saved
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
        // chrome.downloads sees ordinary transfers only. Its id is backed
        // by this item's id, even while the server has yet to reply.
        bool reported = false, reportFinished = false, saveAs = false;
        std::wstring extensionFilename;
        // The last window of its kind closed: it leaves the list when it ends.
        bool leaves = false;
        // Summit named it, so it never replaces a file.
        bool ownName = false;
        // Going on (ResumeDownloads.cpp): the bytes that were there before the
        // engine's download began; the server sent the whole file again; the
        // engine has not let go of the file yet; and the tries after a lost
        // connection, with what had come at the first of them.
        uint64_t base = 0;
        bool restarted = false, closing = false;
        unsigned tries = 0;
        uint64_t reached = 0;
        ULONGLONG retryAt = 0;
        double rate = 0; // bytes a second lately
        ULONGLONG sampled = 0;
        uint64_t sampledBytes = 0;
        fs::path target() const { return fs::path(wide(record.path)); }
        bool active() const { return record.state == DownloadStatus::State::Active; }
        bool paused() const { return record.state == DownloadStatus::State::Paused; }
        // It stays in the list until it ends.
        bool pending() const { return active() || paused(); }
        // From where it stopped, not from the start.
        bool canGoOn() const { return closing || (record.acceptsRanges && !partial.empty()); }
        // The file that holds what has come goes with it.
        ~Item();
    };
    explicit DownloadList(Application&);
    ~DownloadList();

    // A download of a page in this window (or one made again). from: the page
    // began it; a second one without a click or key in between waits for the
    // question about multiple files (#436).
    void track(WKDownloadRef, bool isPrivate, bool isTor, std::shared_ptr<SecureFile> = nullptr, Tab* from = nullptr,
        std::shared_ptr<OffTheRecordVisit> = nullptr, const std::string& page = {}, uint32_t container = 0); // from's, without them
    uint64_t fromExtension(WKDownloadRef, WKStringRef filename, bool saveAs, uint32_t container);
    // A file nobody has asked for yet, not of a Tor window (startSecure). page:
    // the address of the page that links to it.
    bool start(const std::string& url, const std::string& page, bool isPrivate, const std::shared_ptr<OffTheRecordVisit>& = nullptr, uint32_t container = 0);
    // One that comes over https first (#343), a Tor window's always.
    bool startSecure(std::shared_ptr<SecureFile>, const std::string& page, const std::shared_ptr<OffTheRecordVisit>& = nullptr, uint32_t container = 0);
    // Newest first.
    const std::vector<std::unique_ptr<Item>>& items() const { return fItems; }
    Item* find(uint64_t id) const;
    std::wstring statusText(const Item&) const;
    size_t running() const;
    // Those that quitting would lose; the others are paused.
    size_t lostByQuitting() const;
    // How much of the running downloads has come, 0 to 1; -1 when a size is
    // not known, nullopt when nothing runs.
    std::optional<double> progress() const;
    // One failed since the panel was last open.
    bool failed() const { return fFailed; }
    void seen();

    // Stops it and keeps what has come, for retry(), also after a restart (#955).
    void pause(uint64_t id);
    void cancel(uint64_t id);
    // From where it stopped if the server can, or from the start.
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

    // The application's, for the engine's answers and timers; null once it is gone.
    static DownloadList* shared;

    // The last window closed: ends the message loop once the downloads stopped.
    void quit();

private:
    struct Client;
    struct Check;
    Item* find(WKDownloadRef) const;
    fs::path freePlace(const fs::path& folder, const std::wstring& name, const Item* own) const;
    WKStringRef destination(WKDownloadRef, WKURLResponseRef, WKStringRef suggested); // where it is written
    void started(Item&);
    void fail(Item&, const std::string& error, bool keep = false); // keep: what has come
    void lost(Item&, WKErrorRef);
    void afresh(Item&); // the server has another file by now
    void engineClosed(uint64_t id, const fs::path&);
    void keepPartial(Item&); // under a name that says what it is
    void dropPartial(Item&);
    void restore(Item&); // one that an earlier run did not finish
    void reconnect();
    Item* listWithoutAnswer(WKDownloadRef, const std::string& url); // one that has no place in the list yet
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
        std::string page;
        std::optional<std::weak_ptr<OffTheRecordVisit>> visit;
        uint32_t container = 0; // whose cookies it goes with (#1032)
    };
    bool mayFollow(WKDownloadRef); // asks
    // Until Summit ends; private and Tor windows' sites apart. A visit has its own.
    PerBrowsingKind<std::map<std::string, bool>> fSites;
    PerBrowsingKind<std::map<std::string, std::vector<HeldDownload>>> fHeld; // while the question shows
    std::map<WKDownloadRef, Asking> fAsking;
    uint64_t fNext = 1;
    std::unique_ptr<Check> fCheck;
    std::jthread fLeftovers;
    UINT_PTR fCheckTimer = 0, fChangeTimer = 0, fRetryTimer = 0;
    size_t fCancelling = 0;
    bool fQuitting = false, fFailed = false;
    ITaskbarList3* fTaskbar = nullptr;
};

std::filesystem::path downloadsFolder(); // Windows' own
// The folder of Preferences (#954), or Windows' own when that one cannot be used: `problem` says so.
std::filesystem::path downloadsPlace(std::string* problem = nullptr);
// The mutex of a file in the making, by the name it has until then.
std::wstring heldName(const std::wstring& guid);
// A name that Windows takes and that does nothing by itself in a folder.
std::wstring safeFileName(std::wstring);
// Puts a finished file in its place, with Windows' mark for files from the
// internet (source: the address, or about:internet). Not on the main thread; COM is started there.
bool saveFile(const std::filesystem::path& partial, const std::filesystem::path& target, const std::wstring& source, const std::stop_token&);
}
