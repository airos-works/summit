#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "core/DownloadHistory.h"
#include <functional>
#include <Messenger.h>
#include <OS.h>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

class BMessage;
class BWebKitContext;
namespace summit {
// Sent to the list's listeners (browser windows, their downloads panels)
// when a download started, moved on, ended or was taken off the list.
constexpr uint32 kDownloadsChanged = 'dlch';

// The downloads, newest first, for the toolbar's downloads button and its
// panel in every window. The application feeds it the engine's
// B_WEBKIT_DOWNLOAD_* notifications. The profile keeps the list
// (downloads.json), so that it survives a restart until Clear List, and a
// download that a crash cut off comes back paused, to be resumed. Private
// windows see only their own downloads, which are never written and are
// forgotten (with their partial files) with the private session.
class DownloadList {
public:
    struct Entry : DownloadRecord {
        // The list's own; a download keeps it while it is paused and
        // resumed, each transfer being another engine download.
        uint64 identifier = 0;
        // The engine's download while one runs, else 0.
        uint64 engine = 0;
        // The last one, once it has stopped: an extension's downloads.resume()
        // starts a download that "continues" it.
        uint64 lastEngine = 0;
        bool privateBrowsing = false;
        // The session it began in, set with its first message and kept: it
        // goes on in that one or not at all. tor: the Tor windows'.
        bool tor = false;
        std::weak_ptr<BWebKitContext> session;
        // Its windows have closed: it leaves the list when it ends.
        bool leaving = false;
        // Finished since its window's panel was last open: the button shows a dot.
        bool unseen = false;
        // It started over: the server sent the whole file again.
        bool restarted = false;
        // Failed for want of a connection: the browser continues it shortly.
        bool reconnecting = false;
        // Bytes a second, smoothed over the last updates.
        double rate = 0;
        bigtime_t sampleTime = 0;
        uint64 sampleBytes = 0;
        // Session-only history bookkeeping: resuming this entry does not add
        // another visit. A resume after restarting Summit starts a new visit.
        int64_t historyStarted = 0;
        bool historyRecorded = false, historyTitlePending = false;
        DownloadStatus Status() const;
        // Paused, or failed with its partial file: Resume (or Restart) continues it.
        bool CanContinue() const;
    };
    struct Summary {
        int32 active = 0;
        // Of the active downloads together, 0 to 1; -1 when a size is unknown.
        float progress = -1;
        // Finished downloads the panel has not shown yet, and whether one failed.
        bool unseen = false, unseenFailure = false;
    };
    static DownloadList& Default();

    // Reads the list the profile keeps in file and writes it there from then on.
    void Open(const std::filesystem::path& file);
    // A B_WEBKIT_DOWNLOAD_* notification. A new download takes
    // privateBrowsing; later ones keep what it was.
    struct HistoryChange {
        std::string url, title;
        int64_t started = 0; // microseconds
        bool newVisit = false;
        uint32 container = 0; // of the tab it began in
    };
    // A public download may add a visit or fill its initially missing title.
    // Private windows (and off-the-record visits) and Tor windows (both
    // arguments true) each have a list of their own. A session that has ended
    // (active false) adds nothing to it. container: of the tab it began in.
    std::optional<HistoryChange> Update(const BMessage& notification, bool privateBrowsing, bool tor = false,
        const std::weak_ptr<BWebKitContext>& session = {}, bool active = true, uint32 container = 0);
    std::vector<Entry> Entries(bool privateBrowsing, bool tor = false) const;
    // Every list's.
    std::vector<Entry> AllEntries() const;
    std::optional<Entry> Find(uint64 identifier) const;
    // The entry the engine's download is (or, once it stopped, was) for.
    std::optional<Entry> FindByEngine(uint64 engine) const;
    // A failed entry is to be continued shortly by itself (or no longer is):
    // the panel says so, and the downloads button shows no failure for it.
    void SetReconnecting(uint64 identifier, bool);
    Summary Summarize(bool privateBrowsing, bool tor = false) const;
    // The engine continues the entry as download engine (ResumeDownload).
    void Resumed(uint64 identifier, uint64 engine);
    // It could not: the entry fails with error, keeping its partial file.
    void ResumeFailed(uint64 identifier, const std::string& error);
    // A paused download is given up: cancelled, its partial file removed.
    void Discard(uint64 identifier);
    // A download no longer in progress leaves the list. Its file stays when
    // it is complete; a partial file is removed.
    void Remove(uint64 identifier);
    void ClearFinished(bool privateBrowsing, bool tor = false);
    // Only those selected says so, started since then (seconds) (browsingData).
    void ClearFinished(bool privateBrowsing, bool tor, const std::function<bool(const Entry&)>& selected);
    // The last private (or Tor) window closed, or the last tab of an
    // off-the-record visit: the session's downloads leave the list.
    // Finished files stay. Those still running are returned; they leave when
    // they end (RemoveEnded).
    std::vector<uint64> SessionEnded(const std::shared_ptr<BWebKitContext>&);
    // The containers whose downloads run or can go on.
    std::set<uint32> HeldContainers() const;
    // Whether a leaving download is gone from the list, now or before.
    bool RemoveEnded(uint64 identifier);
    void MarkSeen(bool privateBrowsing, bool tor = false);

    void AddListener(const BMessenger&);
    void RemoveListener(const BMessenger&);

private:
    void Announce();
    // Writes the list (but private downloads) to the profile.
    void Save();
    mutable std::mutex fMutex;
    std::vector<Entry> fEntries;
    std::vector<BMessenger> fListeners;
    std::filesystem::path fFile;
    uint64 fLastIdentifier = 0;
};
}
#endif
