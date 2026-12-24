#pragma once

#include "Browser.h"
#include "core/DownloadHistory.h"

#include <WebKit/WKDownloadRef.h>
#include <thread>

// engine/windows: a download of its own, for one that is made again.
extern "C" __declspec(dllimport) WKDownloadRef WKSummitStartDownload(WKContextRef, WKWebsiteDataStoreRef, WKURLRef);

struct ITaskbarList3;

namespace summit::win {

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
        // Until its last byte has come: the engine's download, which writes
        // to partial.
        Owned<WKDownloadRef> handle;
        fs::path partial;
        // Says to other Summits that partial is in use, as long as this
        // process lives (#788).
        std::unique_ptr<void, decltype(&CloseHandle)> held { nullptr, CloseHandle };
        // Windows checks the finished file before it gets its name.
        bool saving = false;
        double rate = 0; // bytes a second lately
        ULONGLONG sampled = 0;
        uint64_t sampledBytes = 0;
        fs::path target() const { return fs::path(wide(record.path)); }
        bool active() const { return record.state == DownloadStatus::State::Active; }
    };
    explicit DownloadList(Application&);
    ~DownloadList();

    // A download of a page in this window (or one made again).
    void track(WKDownloadRef, bool isPrivate, bool isTor);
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
    // As clear(), and those that are running are not kept for the next start.
    void clearForQuit();

    // The last window closed: ends the message loop once the downloads stopped.
    void quit();

private:
    struct Client;
    struct Check;
    Item* find(WKDownloadRef) const;
    WKStringRef destination(WKDownloadRef, WKURLResponseRef, WKStringRef suggested); // where it is written
    void started(Item&);
    void fail(Item&, const std::string& error);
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
    std::map<WKDownloadRef, std::pair<bool, bool>> fAsking;
    uint64_t fNext = 1;
    std::unique_ptr<Check> fCheck;
    std::jthread fLeftovers;
    UINT_PTR fCheckTimer = 0, fChangeTimer = 0;
    size_t fCancelling = 0;
    bool fQuitting = false, fFailed = false;
    ITaskbarList3* fTaskbar = nullptr;
};
}
