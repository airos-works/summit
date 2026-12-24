// Summit for Linux: bringing another browser's passwords, cookies, open tabs,
// bookmarks and history (#726, core/BrowserImport.h), shared by the GNOME and
// KDE import windows. Nothing it reads reaches a log or a file of its own.
#pragma once

#include "core/BrowserImport.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class ImportJob : public std::enable_shared_from_this<ImportJob> {
public:
    // Whole sentences: what came along, then what did not and why.
    struct Report {
        std::vector<std::string> done, notes;
        bool cancelled = false;
        uint64_t window = 0; // the last one opened for tabs, in front now
        // The browser's search engine (#827), when Summit does not use it
        // yet: the window offers it by name, with engineText before it.
        std::optional<summit::importing::FoundEngine> engine;
        std::string engineText;
    };
    // Starts reading in a thread of its own. Both callbacks run on the main
    // loop: askPassword wants Firefox's primary password (again: the last one
    // was wrong), answered with answerPassword; finished comes once, also
    // after cancel().
    static std::shared_ptr<ImportJob> start(const summit::importing::Source&, uint32_t kinds,
        std::function<void(bool again)> askPassword, std::function<void(const Report&)> finished);
    void answerPassword(std::optional<std::string>);
    // The offered engine becomes Summit's. Says so, or what went wrong.
    static std::string useEngine(const summit::importing::FoundEngine&);
    // Nothing is stored after this unless storing had begun.
    void cancel();

private:
    void read();
    void store();
    void storeCookies();
    void openWindows();
    void step();
    summit::importing::Source fSource;
    uint32_t fKinds = 0;
    std::function<void(bool)> fAskPassword;
    std::function<void(const Report&)> fFinished;
    std::unique_ptr<summit::importing::Imported> fImported;
    summit::importing::EngineAnswer fEngine;
    struct BookmarkPart;
    std::shared_ptr<BookmarkPart> fBookmarks;
    Report fReport;
    size_t fPending = 0;
    std::atomic<bool> fCancelled { false };
    std::mutex fMutex;
    std::condition_variable fAnswered;
    std::optional<std::optional<std::string>> fAnswer;
};

} // namespace summit::desktop
