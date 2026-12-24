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
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;

class Downloads {
public:
    struct Item {
        uint64_t id = 0;
        summit::DownloadRecord record;
        bool isPrivate = false;
        // From a Tor window (#556): it is made again only through tor.
        bool isTor = false;
        // While it runs: the engine's download, and its recent speed.
        WebKitDownload* download = nullptr;
        double rate = 0;
        int64_t sampleTime = 0;
        uint64_t sampleBytes = 0;
        bool cancelled = false;
        // Why Summit ended it (stopped).
        std::string stopped;
        // When extensions last heard of its progress (ms).
        int64_t reported = 0;
        // The page it was downloaded from (normal windows; #436).
        std::string referrer;
        // A private window's, while it runs: where its data is (#788), and
        // whether it may replace the file it is saved as.
        std::unique_ptr<PrivateDownload> held;
        bool overwrite = false;
    };

    explicit Downloads(Browser&);
    ~Downloads();

    // The list of earlier runs (newest first).
    void load(const std::filesystem::path& file);
    // A download the engine started (in a private window's session or not).
    void track(WebKitDownload*, bool isPrivate, bool isTor = false);
    bool tracks(WebKitDownload* download) { return itemFor(download); }
    // Its row goes on with another download of the same file.
    void replace(WebKitDownload*, WebKitDownload* next);
    // Summit ends it, and says why in its row; 0 when it has none.
    uint64_t stopped(WebKitDownload*, const std::string& why);

    // The file the engine writes for a download that goes to TARGET.
    std::string destination(WebKitDownload*, const std::filesystem::path& target, bool overwrite);

    // Newest first.
    const std::vector<std::unique_ptr<Item>>& items() const { return fItems; }
    const Item* find(uint64_t id) const;
    // The second line of its row (core/DownloadText).
    std::string statusText(const Item&) const;
    // How much has arrived, 0 to 1; -1 when the size is unknown.
    double fraction(const Item&) const;
    bool running() const;

    void cancel(uint64_t id);
    // Starts a failed or cancelled download again.
    void retry(uint64_t id);
    // The file with its application, or the folder with the file selected.
    // A program, script, package or web page asks first (#436).
    void open(uint64_t id);
    void show(uint64_t id);
    void remove(uint64_t id);
    // Forgets the downloads that are not running.
    void clear();

private:
    Item* findItem(uint64_t id);
    Item* itemFor(WebKitDownload*);
    void finish(Item&);
    void watch(WebKitDownload*);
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
