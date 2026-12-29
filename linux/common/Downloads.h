// Summit for Linux: the downloads list both interfaces show (a panel of the
// window, as other browsers have): the engine's downloads as they go, and the
// finished ones of earlier runs, kept as air/OS keeps them (core/DownloadHistory,
// downloads.json; private windows' downloads are never written there).
#pragma once

#include "common/PrivateDownload.h"
#include "core/DownloadHistory.h"

#include <wpe/webkit.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;

// Ends it, the only way to do so: the engine does not survive a second
// webkit_download_cancel before it has answered the first.
void CancelDownload(WebKitDownload*);

// The engine's call for the rest of an unfinished file, from byte FROM on
// (#955). An engine without it cannot pause downloads.
bool CanContinueDownloads();
WebKitDownload* ContinueDownload(WebKitNetworkSession*, const std::string& url, const std::string& referrer, uint64_t from, const std::string& validator);
// The whole of it once more, when its page has gone: with the cookies of its
// site, which a request without a page has none of (an older engine: none).
WebKitDownload* DownloadAgain(WebKitNetworkSession*, const std::string& url, const std::string& referrer);

class Downloads {
public:
    struct Move;
    struct Item {
        uint64_t id = 0;
        summit::DownloadRecord record;
        bool isPrivate = false;
        // From a Tor window (#556): it is made again only through tor.
        bool isTor = false;
        // A private or Tor window's: it leaves the list with the last window of
        // its kind. leaves: that one has closed, and it goes when it ends.
        bool ofWindows = false, leaves = false;
        // While it runs: the engine's download, and its recent speed.
        WebKitDownload* download = nullptr;
        double rate = 0;
        int64_t sampleTime = 0;
        uint64_t sampleBytes = 0;
        bool cancelled = false;
        // It ends because the person pauses it.
        bool pausing = false;
        // It goes on in an unfinished file, which had this much (0: from the
        // start). started: the server has answered. again: with the whole file.
        uint64_t before = 0;
        bool started = false, again = false;
        // Why Summit ended it (stopped).
        std::string stopped;
        // When extensions last heard of its progress (ms).
        int64_t reported = 0;
        // The page it was downloaded from (normal windows; #436).
        std::string referrer;
        // The Referer it was asked for with: the page's policy may allow less
        // of the address, or none.
        std::string sentReferrer;
        // Where its data is while it runs, and whether it may replace the
        // file it is saved as: a private window's (#788), and one that goes
        // to a folder the network process cannot write to.
        std::unique_ptr<PrivateDownload> held;
        bool overwrite = false;
        // Complete, and on its way to another disk (or there).
        std::shared_ptr<Move> move;
    };

    explicit Downloads(Browser&);
    ~Downloads();

    // The list of earlier runs (newest first).
    void load(const std::filesystem::path& file);
    // A download the engine started in that session.
    void track(WebKitDownload*, WebKitNetworkSession*);
    bool tracks(WebKitDownload* download) { return itemFor(download); }
    // The containers of those that run or are paused.
    std::set<uint32_t> containers() const;
    // Those that run in it end.
    void containerRemoved(uint32_t);
    // Its row goes on with another download of the same file.
    void replace(WebKitDownload*, WebKitDownload* next);
    // Summit ends it, and says why in its row; 0 when it has none.
    uint64_t stopped(WebKitDownload*, const std::string& why);

    // The file the engine writes for a download that goes to TARGET.
    std::string destination(WebKitDownload*, const std::filesystem::path& target, bool overwrite);

    // Newest first.
    const std::vector<std::unique_ptr<Item>>& items() const { return fItems; }
    // A private or Tor window's, by its file.
    bool isPrivateFile(const std::string& path) const
    {
        for (const auto& item : fItems)
            if (item->isPrivate && item->record.path == path)
                return true;
        return false;
    }
    const Item* find(uint64_t id) const;
    // The second line of its row (core/DownloadText).
    std::string statusText(const Item&) const;
    // The file of a finished download while it is there, or nothing: only that
    // can be dragged out of the list.
    std::string fileToDrag(uint64_t id) const;
    // It went to another program: a private window's stays out of the
    // desktop's list of recent files.
    void draggedAway(uint64_t id) const;
    // How much has arrived, 0 to 1; -1 when the size is unknown.
    double fraction(const Item&) const;
    bool running() const;

    // Pause and Resume (#955): what has arrived stays (FILE.wkdownload), and the
    // rest is asked for later, also after a restart. Only where the server
    // sends parts, and never a private or Tor window's.
    bool canPause(const Item&) const;
    bool canResume(const Item&) const;
    // Its container has been removed (#528): nothing starts, and it says so.
    bool containerGone(const Item&) const;
    void pause(uint64_t id);
    void resume(uint64_t id);
    // The place of a download that goes on; empty for others.
    std::string continues(WebKitDownload*);
    // Before Summit ends: files on their way to another disk arrive, or stay
    // in the folder for downloads when that takes too long.
    void quit();

    void cancel(uint64_t id);
    // Starts a failed or cancelled download again.
    void retry(uint64_t id);
    // The file with its application, or the folder with the file selected.
    // A program, script, package or web page asks first (#436).
    void open(uint64_t id);
    void show(uint64_t id);
    void remove(uint64_t id);
    // The last private or Tor window closed: their downloads leave the list,
    // the ones that run when they end. The files stay.
    void windowsClosed(bool tor);
    // Whether one of those runs still.
    bool leaving(bool tor) const;
    // Forgets the downloads that are not running; the paused ones, which are
    // not done with, only when asked to.
    void clear(bool paused = false);

private:
    Item* findItem(uint64_t id);
    Item* itemFor(WebKitDownload*);
    void finish(Item&);
    // What the server's answer says about resuming.
    void answered(Item&);
    // Forgets an unfinished file.
    void discard(Item&);
    void watch(WebKitDownload*);
    // Copies a complete file to the disk it goes to, then finishes it.
    void moveToDisk(Item&);
    void moved(Item&);
    // Tells extensions (chrome.downloads) of a normal window's download.
    void report(Item&, const char* event);
    void changedSoon();
    void notify();
    void save();

    Browser& fBrowser;
    std::filesystem::path fFile;
    std::vector<std::unique_ptr<Item>> fItems;
    uint64_t fNextId = 1;
    guint fNotifySource = 0;
};

} // namespace summit::desktop
