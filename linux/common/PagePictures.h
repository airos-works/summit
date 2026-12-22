#pragma once
// Pictures of a page (#711, core's PageCapture.h): the visible page, all of
// it or an area, for the clipboard or a PNG file. docs/linux.md.
#include "core/PageCapture.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

class PagePictures {
public:
    enum class Kind { Visible, Page, Area };

    explicit PagePictures(Browser& browser)
        : fBrowser(browser)
    {
    }

    // One at a time: another one in work is cancelled. The window's message
    // bar shows the progress with Cancel, then Copy and Save….
    void start(Tab&, Kind);
    // Another tab is shown, or this one's page or window went.
    void left(const Tab&);
    void cancel();

private:
    struct Job;
    using JobPointer = std::shared_ptr<Job>;
    using Step = std::function<void(const std::string&)>;

    // The tab's page while the job goes on; else null.
    Tab* tabOf(const JobPointer&) const;
    void evaluate(const JobPointer&, const char* script, Step next);
    void prepare(const JobPointer&);
    void measure(const JobPointer&);
    void pollArea(const JobPointer&);
    void take(const JobPointer&);
    void takeTile(const JobPointer&, size_t index);
    void taken(const JobPointer&, size_t index, const uint8_t* pixels, int width, int height, int stride, int x, int y);
    void encode(const JobPointer&);
    void done(const JobPointer&);
    void message(const JobPointer&, const std::string& text, bool cancel);
    void end(const JobPointer&, const std::string& notice);

    Browser& fBrowser;
    JobPointer fJob;
};

} // namespace summit::desktop
